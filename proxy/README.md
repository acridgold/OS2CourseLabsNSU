# HTTP/1.0 proxy

Сборка и автозапуск: `make`

Запуск на порту 80: `sudo ./proxy`

Тестовый порт: `./proxy 8080`

HTTP-прокси `127.0.0.1:80` в клиенте.
Поддерживается GET с абсолютным URL `http://host/path`.
HTTPS/CONNECT и POST не реализованы. Кэш хранится в RAM до остановки.

Нагрузочный тест уже запущенного прокси на порту 80 (200 потоков, файлы ~20 МБ из интернета, вывод RPS):
`docs/tests/load_test.sh` (или `./docs/tests/load_test.sh URL ...`). Скачанные файлы сохраняются в `run/`.

Запуск с параметрами:
```bash
THREADS=200 DURATION=30 PROXY_PORT=80 ./docs/tests/load_test.sh
```