from __future__ import annotations

import os
import socket
import subprocess
import threading
import time
from collections import Counter
from dataclasses import dataclass
from pathlib import Path
from typing import Callable

import pytest


PROXY_DIR = Path(__file__).resolve().parents[2]
PROXY_BINARY = PROXY_DIR / "proxy"
SOCKET_TIMEOUT = 5.0
OriginHandler = Callable[[socket.socket, str, dict[str, str]], None]


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as listener:
        listener.bind(("127.0.0.1", 0))
        return listener.getsockname()[1]


def make_response(body: bytes, status: str = "200 OK", headers: dict[str, str] | None = None) -> bytes:
    response_headers = {"Content-Length": str(len(body)), "Connection": "close"}
    if headers:
        response_headers.update(headers)
    head = f"HTTP/1.0 {status}\r\n" + "".join(
        f"{name}: {value}\r\n" for name, value in response_headers.items()
    )
    return head.encode("ascii") + b"\r\n" + body


class TcpOrigin:
    """Minimal configurable TCP origin that records upstream requests verbatim."""

    def __init__(self, port: int | None = None):
        self._listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self._listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self._listener.bind(("127.0.0.1", port or 0))
        self._listener.listen(256)
        self._listener.settimeout(0.2)
        self.port = self._listener.getsockname()[1]
        self._stop = threading.Event()
        self._lock = threading.Lock()
        self._changed = threading.Condition(self._lock)
        self._routes: dict[str, OriginHandler] = {}
        self._counts: Counter[str] = Counter()
        self.requests: list[tuple[str, dict[str, str]]] = []
        self._accept_thread = threading.Thread(target=self._accept, daemon=True)
        self._accept_thread.start()

    def route(self, path: str, handler: OriginHandler) -> None:
        with self._lock:
            self._routes[path] = handler

    def count(self, path: str) -> int:
        with self._lock:
            return self._counts[path]

    @property
    def total_requests(self) -> int:
        with self._lock:
            return sum(self._counts.values())

    def wait_for_count(self, path: str, count: int = 1, timeout: float = SOCKET_TIMEOUT) -> bool:
        deadline = time.monotonic() + timeout
        with self._changed:
            while self._counts[path] < count:
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    return False
                self._changed.wait(remaining)
            return True

    def url(self, path: str = "/") -> str:
        return f"http://127.0.0.1:{self.port}{path}"

    def close(self) -> None:
        self._stop.set()
        try:
            self._listener.close()
        except OSError:
            pass
        self._accept_thread.join(timeout=1)

    def _accept(self) -> None:
        while not self._stop.is_set():
            try:
                connection, _ = self._listener.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            threading.Thread(target=self._handle, args=(connection,), daemon=True).start()

    def _handle(self, connection: socket.socket) -> None:
        connection.settimeout(SOCKET_TIMEOUT)
        try:
            request = bytearray()
            while b"\r\n\r\n" not in request and len(request) <= 65536:
                chunk = connection.recv(4096)
                if not chunk:
                    return
                request.extend(chunk)
            first_line, _, remainder = bytes(request).partition(b"\r\n")
            request_line = first_line.decode("latin-1")
            parts = request_line.split(" ")
            path = parts[1] if len(parts) > 1 else ""
            headers: dict[str, str] = {}
            for line in remainder.split(b"\r\n"):
                if not line:
                    break
                name, separator, value = line.partition(b":")
                if separator:
                    headers[name.decode("latin-1").strip().lower()] = value.decode("latin-1").strip()

            with self._changed:
                self._counts[path] += 1
                self.requests.append((request_line, headers))
                handler = self._routes.get(path)
                self._changed.notify_all()

            if handler:
                handler(connection, request_line, headers)
            else:
                connection.sendall(make_response(b"not found", "404 Not Found"))
        except (BrokenPipeError, ConnectionResetError, OSError, socket.timeout):
            pass
        finally:
            try:
                connection.close()
            except OSError:
                pass


@dataclass
class ProxyProcess:
    port: int
    process: subprocess.Popen[str]

    def stop(self) -> None:
        if self.process.poll() is None:
            self.process.terminate()
            try:
                self.process.wait(timeout=2)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait(timeout=2)

    @property
    def alive(self) -> bool:
        return self.process.poll() is None


def start_proxy(port: int | None = None) -> ProxyProcess:
    listen_port = port or free_port()
    process = subprocess.Popen(
        [str(PROXY_BINARY), str(listen_port)],
        cwd=PROXY_DIR,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
        text=True,
    )
    deadline = time.monotonic() + SOCKET_TIMEOUT
    while time.monotonic() < deadline:
        if process.poll() is not None:
            stderr = process.stderr.read() if process.stderr else ""
            raise RuntimeError(f"proxy не запустился (код {process.returncode}): {stderr}")
        try:
            with socket.create_connection(("127.0.0.1", listen_port), timeout=0.1):
                return ProxyProcess(listen_port, process)
        except OSError:
            time.sleep(0.02)
    process.terminate()
    process.wait(timeout=2)
    stderr = process.stderr.read() if process.stderr else ""
    raise RuntimeError(f"proxy не начал слушать порт {listen_port}: {stderr}")


def send_request(
    proxy_port: int,
    target: str,
    *,
    method: str = "GET",
    version: str = "HTTP/1.0",
    headers: dict[str, str] | None = None,
    body: bytes = b"",
    timeout: float = SOCKET_TIMEOUT,
) -> bytes:
    request = f"{method} {target} {version}\r\n".encode("ascii")
    for name, value in (headers or {}).items():
        request += f"{name}: {value}\r\n".encode("ascii")
    request += b"\r\n" + body
    with socket.create_connection(("127.0.0.1", proxy_port), timeout=timeout) as client:
        client.settimeout(timeout)
        client.sendall(request)
        client.shutdown(socket.SHUT_WR)
        return receive_to_eof(client)


def receive_to_eof(connection: socket.socket) -> bytes:
    response = bytearray()
    while True:
        chunk = connection.recv(65536)
        if not chunk:
            return bytes(response)
        response.extend(chunk)


def response_status(response: bytes) -> str:
    first_line = response.split(b"\r\n", 1)[0]
    return first_line.decode("latin-1") if first_line else ""


def env_int(name: str, default: int) -> int:
    value = int(os.environ.get(name, default))
    if value < 1:
        raise ValueError(f"{name} must be a positive integer")
    return value


@pytest.fixture(scope="session", autouse=True)
def build_proxy() -> None:
    result = subprocess.run(
        ["make", "-C", str(PROXY_DIR), "proxy"],
        capture_output=True,
        text=True,
        timeout=60,
    )
    if result.returncode:
        pytest.fail(f"Сборка proxy завершилась ошибкой:\n{result.stdout}\n{result.stderr}")


@pytest.fixture
def origin() -> TcpOrigin:
    server = TcpOrigin()
    yield server
    server.close()


@pytest.fixture
def proxy() -> ProxyProcess:
    server = start_proxy()
    yield server
    server.stop()


@pytest.fixture
def proxy_factory():
    processes: list[ProxyProcess] = []

    def start(port: int | None = None) -> ProxyProcess:
        server = start_proxy(port)
        processes.append(server)
        return server

    yield start
    for server in reversed(processes):
        server.stop()