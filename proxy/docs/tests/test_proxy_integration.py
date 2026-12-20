from __future__ import annotations

import socket
import subprocess
from concurrent.futures import ThreadPoolExecutor

import pytest

from conftest import PROXY_BINARY, PROXY_DIR, free_port, make_response, response_status, send_request


def _reply(data: bytes):
    def handler(connection, _request_line, _headers):
        connection.sendall(data)

    return handler


def test_int_01_proxy_starts_and_accepts_connections(proxy):
    assert proxy.alive
    with socket.create_connection(("127.0.0.1", proxy.port), timeout=1):
        pass


@pytest.mark.parametrize("argument", ["0", "-1", "65536", "not-a-port"])
def test_int_02_invalid_listen_port_fails(argument):
    result = subprocess.run(
        [str(PROXY_BINARY), argument],
        cwd=PROXY_DIR,
        capture_output=True,
        text=True,
        timeout=2,
    )
    assert result.returncode != 0
    assert result.stderr.strip()


def test_int_03_port_already_in_use_fails():
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as occupied:
        occupied.bind(("127.0.0.1", 0))
        occupied.listen()
        port = occupied.getsockname()[1]
        result = subprocess.run(
            [str(PROXY_BINARY), str(port)],
            cwd=PROXY_DIR,
            capture_output=True,
            text=True,
            timeout=2,
        )
    assert result.returncode != 0
    assert result.stderr.strip()


def test_int_04_absolute_url_is_forwarded_as_origin_form(proxy, origin):
    expected = make_response(b"origin-ok")
    origin.route("/ok", _reply(expected))

    response = send_request(proxy.port, origin.url("/ok"))

    assert response == expected
    assert origin.wait_for_count("/ok")
    assert origin.requests[0][0] == "GET /ok HTTP/1.0"


@pytest.mark.parametrize(
    ("target_suffix", "expected_path"),
    [("", "/"), ("?query=value", "/?query=value")],
    ids=["no-path", "query-without-path"],
)
def test_int_05_empty_path_and_query_are_forwarded(proxy, origin, target_suffix, expected_path):
    expected = make_response(expected_path.encode())
    origin.route(expected_path, _reply(expected))

    response = send_request(proxy.port, f"http://127.0.0.1:{origin.port}{target_suffix}")

    assert response == expected
    assert origin.wait_for_count(expected_path)
    assert origin.requests[0][0] == f"GET {expected_path} HTTP/1.0"


def test_int_06_nonstandard_origin_port_is_in_host_header(proxy, origin):
    expected = make_response(b"custom-port")
    origin.route("/custom", _reply(expected))

    response = send_request(proxy.port, origin.url("/custom"))

    assert response == expected
    assert origin.wait_for_count("/custom")
    assert origin.requests[0][1].get("host") == f"127.0.0.1:{origin.port}"


@pytest.mark.parametrize(
    "target",
    [
        "https://127.0.0.1/secure",
        "/relative/path",
        "http:///missing-host",
        "http://127.0.0.1:/empty-port",
        "http://127.0.0.1:not-a-port/path",
        "http://127.0.0.1:0/path",
        "http://127.0.0.1:70000/path",
        "http://127.0.0.1:0/path#fragment",
        f"http://{'x' * 300}/path",
    ],
    ids=[
        "https",
        "relative",
        "empty-host",
        "empty-port",
        "nonnumeric-port",
        "zero-port",
        "port-range",
        "fragment",
        "oversized-url",
    ],
)
def test_int_07_invalid_urls_are_rejected_without_origin_request(proxy, origin, target):
    response = send_request(proxy.port, target)
    assert response_status(response).startswith("HTTP/1.0 400 Bad Request")
    assert origin.total_requests == 0


@pytest.mark.parametrize("method", ["POST", "HEAD", "CONNECT"])
def test_int_08_non_get_methods_are_rejected(proxy, origin, method):
    response = send_request(proxy.port, origin.url("/method"), method=method)
    assert response_status(response).startswith("HTTP/1.0 400 Bad Request")
    assert origin.total_requests == 0


def test_int_09_non_http_10_version_is_rejected(proxy, origin):
    response = send_request(proxy.port, origin.url("/version"), version="HTTP/1.1")
    assert response_status(response).startswith("HTTP/1.0 505 HTTP Version Not Supported")
    assert origin.total_requests == 0


def test_int_10_malformed_and_incomplete_requests_close_cleanly(proxy, origin):
    with socket.create_connection(("127.0.0.1", proxy.port), timeout=2) as client:
        client.settimeout(2)
        client.sendall(b"GARBAGE\r\n\r\n")
        malformed_response = bytearray()
        while chunk := client.recv(4096):
            malformed_response.extend(chunk)
    assert response_status(bytes(malformed_response)).startswith("HTTP/1.0 400 Bad Request")

    with socket.create_connection(("127.0.0.1", proxy.port), timeout=2) as client:
        client.settimeout(2)
        client.sendall(f"GET {origin.url('/ok')} HTTP/1.0\r\n".encode())
        client.shutdown(socket.SHUT_WR)
        assert client.recv(4096) == b""

    expected = make_response(b"still-alive")
    origin.route("/ok", _reply(expected))
    assert send_request(proxy.port, origin.url("/ok")) == expected
    assert origin.wait_for_count("/ok")


def test_int_11_oversized_headers_return_431(proxy, origin):
    headers = {"X-Large": "x" * 17000}
    response = send_request(proxy.port, origin.url("/large-header"), headers=headers)
    assert response_status(response).startswith("HTTP/1.0 431 Request Header Fields Too Large")
    assert origin.total_requests == 0


@pytest.mark.parametrize(
    ("headers", "body"),
    [({"Content-Length": "4"}, b"data"), ({"Transfer-Encoding": "chunked"}, b"4\r\ndata\r\n0\r\n\r\n")],
    ids=["content-length", "transfer-encoding"],
)
def test_int_12_request_bodies_are_rejected(headers, body, proxy, origin):
    response = send_request(proxy.port, origin.url("/body"), headers=headers, body=body)
    assert response_status(response).startswith("HTTP/1.0 400 Bad Request")
    assert origin.total_requests == 0


def test_int_13_proxy_builds_upstream_headers(proxy, origin):
    expected = make_response(b"headers")
    origin.route("/headers", _reply(expected))

    response = send_request(
        proxy.port,
        origin.url("/headers"),
        headers={"X-Private-Client-Header": "must-not-pass", "User-Agent": "test-client"},
    )

    assert response == expected
    assert origin.wait_for_count("/headers")
    upstream = origin.requests[0][1]
    assert upstream.get("host") == f"127.0.0.1:{origin.port}"
    assert upstream.get("connection", "").lower() == "close"
    assert "x-private-client-header" not in upstream
    assert "user-agent" not in upstream


def test_int_14_unavailable_origin_returns_502(proxy):
    response = send_request(proxy.port, f"http://127.0.0.1:{free_port()}/unavailable")
    assert response_status(response).startswith("HTTP/1.0 502 Bad Gateway")
    assert proxy.alive


@pytest.mark.parametrize("status", ["404 Not Found", "500 Internal Server Error"])
def test_int_15_origin_error_status_is_forwarded_byte_for_byte(proxy, origin, status):
    body = b"origin-error-body"
    expected = make_response(body, status)
    origin.route("/status", _reply(expected))
    assert send_request(proxy.port, origin.url("/status")) == expected


def test_int_16_binary_response_is_forwarded_byte_for_byte(proxy, origin):
    body = bytes(range(256)) + b"\x00\r\n\xffbinary\x00"
    expected = make_response(body, headers={"Content-Type": "application/octet-stream"})
    origin.route("/binary", _reply(expected))

    assert send_request(proxy.port, origin.url("/binary")) == expected


def test_int_17_client_disconnect_does_not_kill_proxy(proxy, origin):
    large_body = b"disconnect-test" * (512 * 1024)
    origin.route("/large", _reply(make_response(large_body)))
    with socket.create_connection(("127.0.0.1", proxy.port), timeout=2) as client:
        client.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1024)
        client.sendall(f"GET {origin.url('/large')} HTTP/1.0\r\n\r\n".encode())
    assert origin.wait_for_count("/large")

    expected = make_response(b"after-disconnect")
    origin.route("/after", _reply(expected))
    assert send_request(proxy.port, origin.url("/after")) == expected
    assert proxy.alive


def test_int_18_distinct_urls_are_served_concurrently(proxy, origin):
    routes = {f"/parallel/{index}": make_response(f"body-{index}".encode()) for index in range(8)}
    for path, response in routes.items():
        origin.route(path, _reply(response))

    with ThreadPoolExecutor(max_workers=len(routes)) as pool:
        futures = {
            path: pool.submit(send_request, proxy.port, origin.url(path)) for path in routes
        }
        results = {path: future.result(timeout=10) for path, future in futures.items()}

    assert results == routes
    assert all(origin.count(path) == 1 for path in routes)


def test_int_19_error_response_has_valid_http_headers(proxy):
    response = send_request(proxy.port, "/not-an-absolute-url")
    head, separator, body = response.partition(b"\r\n\r\n")
    headers = {}
    for line in head.split(b"\r\n")[1:]:
        name, colon, value = line.partition(b":")
        if colon:
            headers[name.decode("ascii").lower()] = value.decode("ascii").strip()

    assert separator
    assert response_status(response).startswith("HTTP/1.0 400 Bad Request")
    assert headers.get("content-type", "").lower() == "text/plain"
    assert int(headers["content-length"]) == len(body)
    assert headers.get("connection", "").lower() == "close"