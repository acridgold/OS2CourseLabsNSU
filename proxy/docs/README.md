# Тесты HTTP-proxy

Тестовый набор находится в `proxy/docs/tests/` и использует только loopback: внешний HTTP-сервер и привилегированный порт не требуются. Фикстура автоматически собирает `proxy` отдельной целью `make -C proxy proxy`, поднимает тестовый TCP-Origin и запускает отдельный процесс proxy на свободном порту для каждого теста.

Из корня репозитория запустить все сценарии:

```bash
python3 -m pytest -q -c proxy/docs/pytest.ini proxy/docs/tests
```

Только нагрузочные тесты:

```bash
python3 -m pytest -q -c proxy/docs/pytest.ini -m load proxy/docs/tests
```

Для отчёта JUnit XML добавьте `--junitxml=proxy/docs/test-results.xml`. Нагрузочные проверки сохраняют число успешных/ошибочных запросов, время, пропускную способность и p50/p95 как свойства JUnit-тестов.

Профили нагрузки имеют значения по умолчанию из требований и настраиваются переменными окружения:

| Переменная | По умолчанию | Назначение |
|---|---:|---|
| `PROXY_LOAD_COLD_CLIENTS` | 100 | Одновременные клиенты одного холодного ключа |
| `PROXY_LOAD_DISTINCT_CLIENTS` | 50 | Клиенты для параллельных холодных ключей |
| `PROXY_LOAD_DISTINCT_KEYS` | 10 | Число разных URL во втором нагрузочном сценарии |
| `PROXY_LOAD_HIT_REQUESTS` | 1000 | Запросы к прогретому кэшу |
| `PROXY_LOAD_HIT_WORKERS` | 50 | Параллельные клиенты для попаданий в кэш |

Например, для короткой локальной проверки можно уменьшить параметры:

```bash
PROXY_LOAD_COLD_CLIENTS=8 PROXY_LOAD_DISTINCT_CLIENTS=10 \
PROXY_LOAD_DISTINCT_KEYS=2 PROXY_LOAD_HIT_REQUESTS=20 \
PROXY_LOAD_HIT_WORKERS=4 \
python3 -m pytest -q -c proxy/docs/pytest.ini -m load proxy/docs/tests
```

Идентификаторы `INT-*`, `E2E-*` и `LOAD-*` в `REQUIREMENTS_AND_TESTS.md` соответствуют тестам в `test_proxy_integration.py`, `test_proxy_e2e.py` и `test_proxy_load.py`. Тесты фиксируют целевой контракт; известное несоответствие текущей реализации (в частности, потоковая выдача и single-flight) является ожидаемым красным результатом до реализации требований, а не причиной ослаблять проверки.