#include "proxy.h"
#include "monitor.h"

#include <fcntl.h>
#include <locale.h>
#include <ncurses.h>

static volatile sig_atomic_t running = 1;

static void on_signal(int sig)
{
    (void)sig;
    running = 0;
}

static void format_size(size_t size, char* buf, size_t buf_size)
{
    if (size < 1024)
        snprintf(buf, buf_size, "%zu B", size);
    else if (size < 1024 * 1024)
        snprintf(buf, buf_size, "%.1f KB", (double)size / 1024.0);
    else
        snprintf(buf, buf_size, "%.1f MB", (double)size / (1024.0 * 1024.0));
}

static void draw_ui(int port)
{
    size_t conn_count = 0;
    size_t cache_count = 0;

    MonitorConnection* conns = monitor_connections_snapshot(&conn_count);
    MonitorCacheItem* cache = monitor_cache_snapshot(&cache_count);

    int rows = 0;
    int cols = 0;
    getmaxyx(stdscr, rows, cols);

    erase();

    if (rows < 12 || cols < 30)
    {
        mvaddnstr(0, 0, "Окно слишком маленькое. Нажмите q для выхода.", cols - 1);
        refresh();
        monitor_connections_free(conns);
        monitor_cache_free(cache, cache_count);
        return;
    }

    char line[12288];

    snprintf(line, sizeof(line),
             " HTTP Proxy TUI | порт %d | соединений: %zu | страниц в кэше: %zu ",
             port, conn_count, cache_count);
    attron(A_REVERSE | A_BOLD);
    mvaddnstr(0, 0, line, cols);
    attroff(A_REVERSE | A_BOLD);

    int conn_title_y = 2;
    int conn_rows_y = 4;
    int cache_title_y = rows / 2;
    if (cache_title_y < 8)
        cache_title_y = 8;

    attron(A_BOLD);
    snprintf(line, sizeof(line), "Активные соединения (%zu)", conn_count);
    mvaddnstr(conn_title_y, 1, line, cols - 2);
    attroff(A_BOLD);
    mvaddnstr(conn_title_y + 1, 1,
              "ID   КЛИЕНТ                  СОСТОЯНИЕ                   URL", cols - 2);

    int y = conn_rows_y;
    for (size_t i = 0; i < conn_count && y < cache_title_y - 1; i++, y++)
    {
        snprintf(line, sizeof(line), "%-4d %-24s %-27s %s",
                 conns[i].id, conns[i].client, conns[i].state, conns[i].url);
        mvaddnstr(y, 1, line, cols - 2);
    }
    if (conn_count > 0 && y < cache_title_y - 1 && (size_t)(y - conn_rows_y) < conn_count)
    {
        snprintf(line, sizeof(line), "... и ещё %zu",
                 conn_count - (size_t)(y - conn_rows_y));
        mvaddnstr(y, 1, line, cols - 2);
    }

    attron(A_BOLD);
    snprintf(line, sizeof(line), "Кэш (%zu)", cache_count);
    mvaddnstr(cache_title_y, 1, line, cols - 2);
    attroff(A_BOLD);
    mvaddnstr(cache_title_y + 1, 1, "РАЗМЕР       URL", cols - 2);

    y = cache_title_y + 2;
    for (size_t i = 0; i < cache_count && y < rows - 1; i++, y++)
    {
        char size_buf[32];
        format_size(cache[i].size, size_buf, sizeof(size_buf));
        snprintf(line, sizeof(line), "%-12s %s", size_buf, cache[i].key);
        mvaddnstr(y, 1, line, cols - 2);
    }
    if (cache_count > 0 && y < rows - 1 &&
        (size_t)(y - (cache_title_y + 2)) < cache_count)
    {
        snprintf(line, sizeof(line), "... и ещё %zu",
                 cache_count - (size_t)(y - (cache_title_y + 2)));
        mvaddnstr(y, 1, line, cols - 2);
    }

    attron(A_REVERSE);
    snprintf(line, sizeof(line), " q - выход | обновление каждые 100 мс ");
    mvaddnstr(rows - 1, 0, line, cols);
    attroff(A_REVERSE);

    refresh();
    monitor_connections_free(conns);
    monitor_cache_free(cache, cache_count);
}

static int parse_listen_port(int argc, char** argv, int* port)
{
    if (argc > 2)
        return -1;
    if (argc == 1)
    {
        *port = 80;
        return 0;
    }
    if (!argv[1][0] || strspn(argv[1], "0123456789") != strlen(argv[1]))
        return -1;

    errno = 0;
    char* end = NULL;
    long parsed = strtol(argv[1], &end, 10);
    if (errno || !end || *end || parsed < 1 || parsed > 65535)
        return -1;
    *port = (int)parsed;
    return 0;
}

int main(int argc, char** argv)
{
    int port;
    if (parse_listen_port(argc, argv, &port) != 0)
    {
        fprintf(stderr, "Usage: %s [port]\n", argv[0]);
        return 1;
    }

    signal(SIGPIPE, SIG_IGN);

    struct sigaction sa = {0};
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    int server = socket(AF_INET, SOCK_STREAM, 0);
    if (server < 0)
    {
        perror("socket");
        return 1;
    }

    int yes = 1;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons((unsigned short)port);

    if (bind(server, (struct sockaddr*)&addr, sizeof(addr)) < 0 ||
        listen(server, 128) < 0)
    {
        perror("bind/listen");
        close(server);
        return 1;
    }

    int flags = fcntl(server, F_GETFL, 0);
    if (flags >= 0)
        fcntl(server, F_SETFL, flags | O_NONBLOCK);

    proxy_quiet = 1;

    setlocale(LC_ALL, "");
    initscr();
    cbreak();
    noecho();
    curs_set(0);
    keypad(stdscr, TRUE);
    wtimeout(stdscr, 100);

    while (running)
    {
        int ch = getch();
        if (ch == 'q' || ch == 'Q')
            break;

        for (;;)
        {
            int client = accept(server, NULL, NULL);
            if (client < 0)
            {
                if (errno == EINTR)
                    continue;
                break;
            }

            int* arg = malloc(sizeof(int));
            if (!arg)
            {
                close(client);
                continue;
            }
            *arg = client;

            pthread_t thread;
            if (pthread_create(&thread, NULL, handle_client, arg) == 0)
                pthread_detach(thread);
            else
            {
                close(client);
                free(arg);
            }
        }

        draw_ui(port);
    }

    endwin();
    close(server);
    printf("Proxy stopped.\n");
    return 0;
}
