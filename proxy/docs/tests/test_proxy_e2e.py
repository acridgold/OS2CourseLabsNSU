from __future__ import annotations

import socket
import threading
from concurrent.futures import ThreadPoolExecutor

from conftest import TcpOrigin, free_port, make_response, receive_to_eof, send_request


def _reply(data: bytes):
    def handler(connection, _request_line, _headers):
        connection.sendall(data)

    return handler


def _client(proxy_port: int, url: str) -> socket.socket:
    client = socket.create_connection(("127.0.0.1", proxy_port), timeout=3)
    client.settimeout(2)
    client.sendall(f"GET {url} HTTP/1.0\r\n\r\n".encode())
    return client


def test_e2e_01_cold_miss_fetches_complete_response(proxy, origin):
    expected = make_response(b"cold-miss")
    origin.route("/cold", _reply(expected))

    assert send_request(proxy.port, origin.url("/cold")) == expected
    assert origin.count("/cold") == 1


def test_e2e_02_sequential_repeat_is_a_cache_hit(proxy, origin):
    expected = make_response(b"cached")
    origin.route("/cached", _reply(expected))

    assert send_request(proxy.port, origin.url("/cached")) == expected
    assert send_request(proxy.port, origin.url("/cached")) == expected
    assert origin.count("/cached") == 1


def test_e2e_03_query_string_is_part_of_cache_key(proxy, origin):
    expected = {"/query?value=one": make_response(b"one"), "/query?value=two": make_response(b"two")}
    for path, response in expected.items():
        origin.route(path, _reply(response))

    for path, response in expected.items():
        assert send_request(proxy.port, origin.url(path)) == response
        assert send_request(proxy.port, origin.url(path)) == response
    assert all(origin.count(path) == 1 for path in expected)


def test_e2e_04_different_paths_have_independent_cache_entries(proxy, origin):
    expected = {"/left": make_response(b"left"), "/right": make_response(b"right")}
    for path, response in expected.items():
        origin.route(path, _reply(response))

    assert send_request(proxy.port, origin.url("/left")) == expected["/left"]
    assert send_request(proxy.port, origin.url("/right")) == expected["/right"]
    assert send_request(proxy.port, origin.url("/left")) == expected["/left"]
    assert send_request(proxy.port, origin.url("/right")) == expected["/right"]
    assert origin.total_requests == 2


def test_e2e_05_large_response_is_complete_and_cached(proxy, origin):
    body = bytes(range(256)) * (4 * 1024 * 1024 // 256)
    expected = make_response(body)
    origin.route("/large", _reply(expected))

    assert send_request(proxy.port, origin.url("/large"), timeout=15) == expected
    assert send_request(proxy.port, origin.url("/large"), timeout=15) == expected
    assert origin.count("/large") == 1


def test_e2e_06_client_receives_first_chunk_before_origin_finishes(proxy, origin):
    prefix = b"first-origin-chunk"
    suffix = b"-tail-of-response"
    body = prefix + suffix
    response_head = (
        f"HTTP/1.0 200 OK\r\nContent-Length: {len(body)}\r\nConnection: close\r\n\r\n".encode()
    )
    origin_started = threading.Event()
    release_origin = threading.Event()
    finished = threading.Event()

    def delayed(connection, _request_line, _headers):
        connection.sendall(response_head + prefix)
        origin_started.set()
        release_origin.wait(5)
        connection.sendall(suffix)
        finished.set()

    origin.route("/stream", delayed)
    client = _client(proxy.port, origin.url("/stream"))
    early = b""
    try:
        assert origin_started.wait(3)
        try:
            early = client.recv(65536)
        except socket.timeout:
            pass
    finally:
        release_origin.set()
        remainder = receive_to_eof(client)
        client.close()

    assert finished.wait(2)
    assert early, "первые байты ответа должны прийти до завершения Origin"
    assert early + remainder == make_response(body)


def test_e2e_07_same_key_clients_join_one_streaming_load(proxy, origin):
    prefix = b"shared-prefix"
    suffix = b"-shared-suffix"
    body = prefix + suffix
    response_head = (
        f"HTTP/1.0 200 OK\r\nContent-Length: {len(body)}\r\nConnection: close\r\n\r\n".encode()
    )
    started = threading.Event()
    release = threading.Event()

    def delayed(connection, _request_line, _headers):
        connection.sendall(response_head + prefix)
        started.set()
        release.wait(5)
        connection.sendall(suffix)

    origin.route("/single-flight", delayed)
    first = _client(proxy.port, origin.url("/single-flight"))
    second = None
    early_second = b""
    try:
        assert started.wait(3)
        second = _client(proxy.port, origin.url("/single-flight"))
        try:
            early_second = second.recv(65536)
        except socket.timeout:
            pass
    finally:
        release.set()
        first_response = receive_to_eof(first)
        first.close()
        if second:
            second_response = early_second + receive_to_eof(second)
            second.close()
        else:
            second_response = b""

    expected = make_response(body)
    assert early_second, "присоединившийся клиент должен получить накопленный префикс до release"
    assert first_response == expected
    assert second_response == expected
    assert origin.count("/single-flight") == 1


def test_e2e_08_different_origin_downloads_run_in_parallel(proxy, origin):
    paths = ["/parallel-a", "/parallel-b"]
    started = {path: threading.Event() for path in paths}
    release = threading.Event()
    expected = {path: make_response(path.encode()) for path in paths}

    for path in paths:
        def delayed(connection, _request_line, _headers, path=path):
            started[path].set()
            release.wait(5)
            connection.sendall(expected[path])

        origin.route(path, delayed)

    with ThreadPoolExecutor(max_workers=2) as pool:
        futures = [pool.submit(send_request, proxy.port, origin.url(path)) for path in paths]
        try:
            assert all(event.wait(3) for event in started.values())
        finally:
            release.set()
        assert [future.result(timeout=8) for future in futures] == [expected[path] for path in paths]
    assert all(origin.count(path) == 1 for path in paths)


def test_e2e_09_truncated_origin_response_is_not_cached(proxy, origin):
    body = b"complete-body"
    expected = make_response(body)
    partial = body[:5]
    truncated = (
        f"HTTP/1.0 200 OK\r\nContent-Length: {len(body)}\r\nConnection: close\r\n\r\n".encode()
        + partial
    )
    calls = 0
    lock = threading.Lock()

    def first_truncated_then_full(connection, _request_line, _headers):
        nonlocal calls
        with lock:
            calls += 1
            attempt = calls
        connection.sendall(truncated if attempt == 1 else expected)

    origin.route("/truncated", first_truncated_then_full)
    first = send_request(proxy.port, origin.url("/truncated"))
    second = send_request(proxy.port, origin.url("/truncated"))

    assert first == truncated
    assert second == expected
    assert origin.count("/truncated") == 2


def test_e2e_10_failed_origin_can_be_retried(proxy):
    port = free_port()
    url = f"http://127.0.0.1:{port}/recover"
    assert send_request(proxy.port, url).startswith(b"HTTP/1.0 502 Bad Gateway\r\n")

    origin = TcpOrigin(port)
    try:
        expected = make_response(b"recovered")
        origin.route("/recover", _reply(expected))
        assert send_request(proxy.port, url) == expected
        assert origin.count("/recover") == 1
    finally:
        origin.close()


def test_e2e_11_client_disconnect_does_not_cancel_cache_fill(proxy, origin):
    prefix = b"disconnect-prefix"
    suffix = b"-completed-body"
    body = prefix + suffix
    response_head = (
        f"HTTP/1.0 200 OK\r\nContent-Length: {len(body)}\r\nConnection: close\r\n\r\n".encode()
    )
    started = threading.Event()
    release = threading.Event()
    finished = threading.Event()

    def delayed(connection, _request_line, _headers):
        connection.sendall(response_head + prefix)
        started.set()
        release.wait(5)
        connection.sendall(suffix)
        finished.set()

    origin.route("/disconnect", delayed)
    client = _client(proxy.port, origin.url("/disconnect"))
    early = b""
    try:
        assert started.wait(3)
        try:
            early = client.recv(65536)
        except socket.timeout:
            pass
        client.close()
    finally:
        release.set()

    assert finished.wait(3)
    cached = send_request(proxy.port, origin.url("/disconnect"))
    assert early, "клиент должен успеть получить начало ответа до своего отключения"
    assert cached == make_response(body)
    assert origin.count("/disconnect") == 1


def test_e2e_12_complete_404_response_is_cached(proxy, origin):
    expected = make_response(b"not-found", "404 Not Found")
    origin.route("/missing", _reply(expected))

    assert send_request(proxy.port, origin.url("/missing")) == expected
    assert send_request(proxy.port, origin.url("/missing")) == expected
    assert origin.count("/missing") == 1


def test_e2e_13_many_parallel_clients_share_single_origin_fetch(proxy, origin):
    clients = 24
    body = b"parallel-shared" * 1024
    expected = make_response(body)
    origin.route("/many", _reply(expected))

    with ThreadPoolExecutor(max_workers=clients) as pool:
        results = list(pool.map(lambda _: send_request(proxy.port, origin.url("/many")), range(clients)))

    assert results == [expected] * clients
    assert origin.count("/many") == 1
    assert proxy.alive


def test_e2e_14_cache_is_lost_after_proxy_restart(proxy_factory, origin):
    expected = make_response(b"process-local-cache")
    origin.route("/restart", _reply(expected))
    first_proxy = proxy_factory()
    assert send_request(first_proxy.port, origin.url("/restart")) == expected
    assert origin.count("/restart") == 1
    first_proxy.stop()

    second_proxy = proxy_factory(first_proxy.port)
    assert send_request(second_proxy.port, origin.url("/restart")) == expected
    assert origin.count("/restart") == 2


def test_e2e_15_all_waiters_finish_after_shared_origin_load(proxy, origin):
    clients = 6
    body = b"waiters-released"
    expected = make_response(body)
    started = threading.Event()
    release = threading.Event()

    def delayed(connection, _request_line, _headers):
        started.set()
        release.wait(5)
        connection.sendall(expected)

    origin.route("/waiters", delayed)
    barrier = threading.Barrier(clients)

    def request_after_barrier(_index):
        barrier.wait(timeout=3)
        return send_request(proxy.port, origin.url("/waiters"))

    with ThreadPoolExecutor(max_workers=clients) as pool:
        futures = [pool.submit(request_after_barrier, index) for index in range(clients)]
        try:
            assert started.wait(3)
        finally:
            release.set()
        assert [future.result(timeout=8) for future in futures] == [expected] * clients

    assert origin.count("/waiters") == 1
    assert send_request(proxy.port, origin.url("/waiters")) == expected
    assert origin.count("/waiters") == 1


def test_e2e_16_origin_response_without_content_length_ends_at_eof(proxy, origin):
    body = b"close-delimited-body\x00with-binary"
    expected = b"HTTP/1.0 200 OK\r\nConnection: close\r\n\r\n" + body
    origin.route("/close-delimited", _reply(expected))

    assert send_request(proxy.port, origin.url("/close-delimited")) == expected
    assert send_request(proxy.port, origin.url("/close-delimited")) == expected
    assert origin.count("/close-delimited") == 1