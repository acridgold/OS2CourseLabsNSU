from __future__ import annotations

import math
import socket
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass

import pytest

from conftest import env_int, make_response, receive_to_eof, send_request


@dataclass
class Outcome:
    elapsed: float
    response_size: int
    success: bool
    error: str = ""


def _request_and_measure(proxy_port: int, url: str, expected: bytes, barrier=None, sent=None) -> Outcome:
    started = time.perf_counter()
    try:
        if barrier is not None:
            barrier.wait(timeout=15)
        with socket.create_connection(("127.0.0.1", proxy_port), timeout=15) as client:
            client.settimeout(30)
            client.sendall(f"GET {url} HTTP/1.0\r\n\r\n".encode())
            client.shutdown(socket.SHUT_WR)
            if sent is not None:
                sent.set()
            response = receive_to_eof(client)
        elapsed = time.perf_counter() - started
        return Outcome(elapsed, len(response), response == expected, "" if response == expected else "response mismatch")
    except Exception as error:
        return Outcome(time.perf_counter() - started, 0, False, f"{type(error).__name__}: {error}")


def _record_metrics(record_property, outcomes: list[Outcome], elapsed: float, total_bytes: int) -> None:
    successes = sum(outcome.success for outcome in outcomes)
    errors = len(outcomes) - successes
    latencies = sorted(outcome.elapsed for outcome in outcomes)
    p50 = latencies[math.floor((len(latencies) - 1) * 0.50)] if latencies else 0.0
    p95 = latencies[math.floor((len(latencies) - 1) * 0.95)] if latencies else 0.0
    metrics = {
        "requests": len(outcomes),
        "successes": successes,
        "errors": errors,
        "elapsed_seconds": round(elapsed, 6),
        "throughput_requests_per_second": round(successes / elapsed, 3) if elapsed else 0.0,
        "throughput_bytes_per_second": round(total_bytes / elapsed, 3) if elapsed else 0.0,
        "p50_seconds": round(p50, 6),
        "p95_seconds": round(p95, 6),
    }
    for name, value in metrics.items():
        record_property(f"load_{name}", value)


def _outcomes(futures) -> list[Outcome]:
    return [future.result(timeout=45) for future in futures]


@pytest.mark.load
def test_load_01_simultaneous_cold_miss_for_one_key(proxy, origin, record_property):
    clients = env_int("PROXY_LOAD_COLD_CLIENTS", 100)
    body = b"c" * (256 * 1024)
    expected = make_response(body)
    started = threading.Event()
    release = threading.Event()

    def delayed(connection, _request_line, _headers):
        started.set()
        release.wait(20)
        connection.sendall(expected)

    origin.route("/load-cold", delayed)
    barrier = threading.Barrier(clients)
    sent = [threading.Event() for _ in range(clients)]
    start_time = time.perf_counter()
    with ThreadPoolExecutor(max_workers=clients) as pool:
        futures = [
            pool.submit(_request_and_measure, proxy.port, origin.url("/load-cold"), expected, barrier, sent[index])
            for index in range(clients)
        ]
        try:
            assert started.wait(10), "Origin не получил ни одного запроса"
            assert all(event.wait(15) for event in sent), "не все клиенты отправили запросы"
        finally:
            release.set()
        results = _outcomes(futures)

    elapsed = time.perf_counter() - start_time
    _record_metrics(record_property, results, elapsed, len(expected) * clients)
    assert all(result.success for result in results), [result.error for result in results if not result.success]
    assert origin.count("/load-cold") == 1


@pytest.mark.load
def test_load_02_parallel_cold_misses_for_distinct_keys(proxy, origin, record_property):
    clients = env_int("PROXY_LOAD_DISTINCT_CLIENTS", 50)
    keys = env_int("PROXY_LOAD_DISTINCT_KEYS", 10)
    paths = [f"/load-key-{index}" for index in range(keys)]
    bodies = {
        path: ((path.encode() + b"-") * math.ceil((1024 * 1024) / (len(path) + 1)))[: 1024 * 1024]
        for path in paths
    }
    expected = {path: make_response(body) for path, body in bodies.items()}
    started = {path: threading.Event() for path in paths}
    release = threading.Event()

    for path in paths:
        def delayed(connection, _request_line, _headers, path=path):
            started[path].set()
            release.wait(20)
            connection.sendall(expected[path])

        origin.route(path, delayed)

    assignments = [paths[index % keys] for index in range(clients)]
    barrier = threading.Barrier(clients)
    sent = [threading.Event() for _ in range(clients)]
    start_time = time.perf_counter()
    with ThreadPoolExecutor(max_workers=clients) as pool:
        futures = [
            pool.submit(
                _request_and_measure,
                proxy.port,
                origin.url(path),
                expected[path],
                barrier,
                sent[index],
            )
            for index, path in enumerate(assignments)
        ]
        try:
            assert all(event.wait(10) for event in started.values()), "не все ключи начали загрузку параллельно"
            assert all(event.wait(15) for event in sent), "не все клиенты отправили запросы"
        finally:
            release.set()
        results = _outcomes(futures)

    elapsed = time.perf_counter() - start_time
    total_bytes = sum(len(expected[path]) for path in assignments)
    _record_metrics(record_property, results, elapsed, total_bytes)
    assert all(result.success for result in results), [result.error for result in results if not result.success]
    assert all(origin.count(path) == 1 for path in paths)


@pytest.mark.load
def test_load_03_parallel_hits_on_warmed_cache(proxy, origin, record_property):
    request_count = env_int("PROXY_LOAD_HIT_REQUESTS", 1000)
    workers = min(env_int("PROXY_LOAD_HIT_WORKERS", 50), request_count)
    paths = [f"/load-warm-{index}" for index in range(10)]
    expected = {
        path: make_response(
            ((f"warm-{index}-".encode()) * math.ceil((256 * 1024) / len(f"warm-{index}-")))[: 256 * 1024]
        )
        for index, path in enumerate(paths)
    }
    for path, response in expected.items():
        origin.route(path, lambda connection, _line, _headers, response=response: connection.sendall(response))
        assert send_request(proxy.port, origin.url(path), timeout=15) == response
    initial_counts = {path: origin.count(path) for path in paths}

    def worker(worker_index: int) -> list[Outcome]:
        results = []
        iterations = request_count // workers + (1 if worker_index < request_count % workers else 0)
        for iteration in range(iterations):
            path = paths[(worker_index + iteration) % len(paths)]
            results.append(_request_and_measure(proxy.port, origin.url(path), expected[path]))
        return results

    start_time = time.perf_counter()
    with ThreadPoolExecutor(max_workers=workers) as pool:
        grouped = list(pool.map(worker, range(workers)))
    elapsed = time.perf_counter() - start_time
    results = [outcome for group in grouped for outcome in group]
    total_bytes = sum(outcome.response_size for outcome in results if outcome.success)
    _record_metrics(record_property, results, elapsed, total_bytes)
    assert len(results) == request_count
    assert all(result.success for result in results), [result.error for result in results if not result.success]
    assert {path: origin.count(path) for path in paths} == initial_counts