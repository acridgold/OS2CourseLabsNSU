#include "proxy.h"
#include "monitor.h"

#include <ctype.h>
#include <limits.h>
#include <sys/time.h>

#define RED "\033[31m"
#define GREEN "\033[32m"
#define ORANGE_BRACKET "\033[43m"
#define BLUE_BRACKET "\033[44m"
#define NOCOLOR "\033[0m"


int proxy_quiet = 0;

typedef struct
{
    char host[256], port[16], host_header[272], path[8192];
} Url;

typedef struct
{
    CacheEntry* entry;
    Url url;
} LoaderTask;

#define ORIGIN_HEADER_LIMIT 65536
#define ORIGIN_READ_SIZE 8192

static int send_all(int fd, const void* data, size_t size)
{
    const unsigned char* cursor = data;
    while (size)
    {
        ssize_t n = send(fd, cursor, size, MSG_NOSIGNAL);
        if (n <= 0)
        {
            if (n < 0 && errno == EINTR)
                continue;
            return -1;
        }
        cursor += n;
        size -= (size_t)n;
    }
    return 0;
}

static int parse_url(const char* s, Url* u)
{
    if (strncmp(s, "http://", 7) != 0 || strchr(s, '#')) return -1;
    const char* host = s + 7;
    const char* end = strpbrk(host, "/?");
    if (!end)
        end = host + strlen(host);
    if (end == host || memchr(host, '@', (size_t)(end - host)) ||
        memchr(host, '[', (size_t)(end - host)) || memchr(host, ']', (size_t)(end - host)))
        return -1;

    const char* colon = memchr(host, ':', (size_t)(end - host));
    if (colon && memchr(colon + 1, ':', (size_t)(end - colon - 1)))
        return -1;
    size_t n = (size_t)((colon ? colon : end) - host);
    if (!n || n >= sizeof(u->host)) return -1;
    for (size_t i = 0; i < n; i++)
        if (isspace((unsigned char)host[i]) || (unsigned char)host[i] < 0x21)
            return -1;
    memcpy(u->host, host, n);
    u->host[n] = '\0';
    strcpy(u->port, "80");

    if (colon)
    {
        n = (size_t)(end - colon - 1);
        if (!n || n >= sizeof(u->port)) return -1;
        for (size_t i = 0; i < n; i++)
            if (!isdigit((unsigned char)colon[1 + i]))
                return -1;
        memcpy(u->port, colon + 1, n);
        u->port[n] = '\0';

        errno = 0;
        char* port_end = NULL;
        long port_number = strtol(u->port, &port_end, 10);
        if (errno || !port_end || *port_end || port_number < 1 || port_number > 65535)
            return -1;
    }

    if (strcmp(u->port, "80") == 0)
        snprintf(u->host_header, sizeof(u->host_header), "%s", u->host);
    else
        snprintf(u->host_header, sizeof(u->host_header), "%s:%s", u->host, u->port);

    int path_length;
    if (*end == '?')
        path_length = snprintf(u->path, sizeof(u->path), "/%s", end);
    else if (*end == '/')
        path_length = snprintf(u->path, sizeof(u->path), "%s", end);
    else
        path_length = snprintf(u->path, sizeof(u->path), "/");
    if (path_length < 0 || (size_t)path_length >= sizeof(u->path))
        return -1;
    return 0;
}

static int connect_origin(const char* host, const char* port)
{
    struct addrinfo hints = {0}, *list, *p;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_family = AF_UNSPEC;
    if (getaddrinfo(host, port, &hints, &list) != 0) return -1;

    int fd = -1;
    for (p = list; p; p = p->ai_next)
    {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd >= 0 && connect(fd, p->ai_addr, p->ai_addrlen) == 0) break;
        if (fd >= 0) close(fd);
        fd = -1;
    }
    freeaddrinfo(list);
    return fd;
}

static size_t find_header_end(const unsigned char* data, size_t size)
{
    for (size_t i = 0; i + 3 < size; i++)
    {
        if (data[i] == '\r' && data[i + 1] == '\n' &&
            data[i + 2] == '\r' && data[i + 3] == '\n')
            return i + 4;
    }
    return 0;
}

static int parse_response_content_length(const unsigned char* headers, size_t size,
                                         size_t* content_length)
{
    size_t first_line = 0;
    while (first_line + 1 < size &&
           !(headers[first_line] == '\r' && headers[first_line + 1] == '\n'))
        first_line++;
    if (first_line + 1 >= size)
        return -1;

    int found = 0;
    size_t parsed_length = 0;
    size_t offset = first_line + 2;
    while (offset + 1 < size)
    {
        size_t end = offset;
        while (end + 1 < size && !(headers[end] == '\r' && headers[end + 1] == '\n'))
            end++;
        if (end + 1 >= size)
            return -1;
        if (end == offset)
            break;
        size_t line_end = end;

        const unsigned char* colon = memchr(headers + offset, ':', end - offset);
        if (colon && (size_t)(colon - (headers + offset)) == 14 &&
            strncasecmp((const char*)headers + offset, "Content-Length", 14) == 0)
        {
            size_t value_start = (size_t)(colon - headers) + 1;
            while (value_start < end && (headers[value_start] == ' ' || headers[value_start] == '\t'))
                value_start++;
            while (end > value_start && (headers[end - 1] == ' ' || headers[end - 1] == '\t'))
                end--;
            if (value_start == end)
                return -1;

            size_t value = 0;
            for (size_t i = value_start; i < end; i++)
            {
                if (!isdigit(headers[i]) || value > (SIZE_MAX - (size_t)(headers[i] - '0')) / 10)
                    return -1;
                value = value * 10 + (size_t)(headers[i] - '0');
            }
            if (found && value != parsed_length)
                return -1;
            parsed_length = value;
            found = 1;
        }
        offset = line_end + 2;
    }

    if (found)
        *content_length = parsed_length;
    return found;
}

static void* origin_loader(void* argument)
{
    LoaderTask* task = argument;
    CacheEntry* entry = task->entry;
    int origin = connect_origin(task->url.host, task->url.port);
    int failed = origin < 0;

    if (origin >= 0)
    {
        char request[9000];
        int length = snprintf(request, sizeof(request),
                              "GET %s HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n",
                              task->url.path, task->url.host_header);
        if (length < 0 || (size_t)length >= sizeof(request) ||
            send_all(origin, request, (size_t)length) < 0)
            failed = 1;
    }

    unsigned char buffer[ORIGIN_READ_SIZE];
    unsigned char response_headers[ORIGIN_HEADER_LIMIT + ORIGIN_READ_SIZE];
    size_t response_headers_size = 0;
    size_t content_length = 0;
    size_t body_received = 0;
    int has_content_length = 0;
    int headers_complete = 0;
    int response_complete = 0;

    while (!failed && !response_complete)
    {
        ssize_t received = recv(origin, buffer, sizeof(buffer), 0);
        if (received < 0 && errno == EINTR)
            continue;
        if (received < 0)
        {
            failed = 1;
            break;
        }
        if (received == 0)
            break;

        size_t append_size = (size_t)received;
        if (!headers_complete)
        {
            size_t previous_size = response_headers_size;
            if (response_headers_size + append_size > sizeof(response_headers))
            {
                failed = 1;
                break;
            }
            memcpy(response_headers + response_headers_size, buffer, append_size);
            response_headers_size += append_size;

            size_t header_end = find_header_end(response_headers, response_headers_size);
            if (!header_end)
            {
                if (response_headers_size > ORIGIN_HEADER_LIMIT ||
                    cache_append(entry, buffer, append_size) != 0)
                    failed = 1;
                continue;
            }

            if (header_end > ORIGIN_HEADER_LIMIT)
            {
                failed = 1;
                break;
            }
            int parsed = parse_response_content_length(response_headers, header_end, &content_length);
            if (parsed < 0)
            {
                failed = 1;
                break;
            }
            has_content_length = parsed;
            headers_complete = 1;

            size_t header_bytes_in_chunk = header_end - previous_size;
            size_t body_bytes_in_chunk = append_size - header_bytes_in_chunk;
            size_t allowed_body = body_bytes_in_chunk;
            if (has_content_length && allowed_body > content_length)
                allowed_body = content_length;
            append_size = header_bytes_in_chunk + allowed_body;
            body_received = allowed_body;
        }
        else if (has_content_length)
        {
            size_t remaining = content_length - body_received;
            if (append_size > remaining)
                append_size = remaining;
            body_received += append_size;
        }

        if (cache_append(entry, buffer, append_size) != 0)
        {
            failed = 1;
            break;
        }
        if (headers_complete && has_content_length && body_received == content_length)
            response_complete = 1;
    }

    if (origin >= 0)
        close(origin);

    if (!failed && !response_complete)
        response_complete = headers_complete &&
                            (!has_content_length || body_received == content_length);

    if (failed || !response_complete)
        cache_fail(entry);
    else
        cache_complete(entry);

    cache_release(entry);
    free(task);
    return NULL;
}

static void error_response(int fd, const char* status, const char* message)
{
    char buf[1024];
    int n = snprintf(buf, sizeof(buf),
                     "HTTP/1.0 %s\r\nContent-Type: text/plain\r\n"
                     "Content-Length: %zu\r\nConnection: close\r\n\r\n%s\n",
                     status, strlen(message) + 1, message);
    if (n > 0 && (size_t)n < sizeof(buf))
        send_all(fd, buf, (size_t)n);
}

static void get_client_address(int fd, char* result, size_t size)
{
    struct sockaddr_storage addr;
    socklen_t addr_len = sizeof(addr);

    char ip[INET6_ADDRSTRLEN];
    char port[16];

    if (getpeername(fd, (struct sockaddr*)&addr, &addr_len) == 0 &&
        getnameinfo((struct sockaddr*)&addr, addr_len,
                    ip, sizeof(ip),
                    port, sizeof(port),
                    NI_NUMERICHOST | NI_NUMERICSERV) == 0)
    {
        snprintf(result, size, "%s:%s", ip, port);
    }
    else
    {
        snprintf(result, size, "неизвестный адрес");
    }
}

static void finish_client(int conn_id, int client)
{
    monitor_conn_close(conn_id);
    close(client);
}

static void discard_pending_request_data(int client)
{
    struct timeval timeout = {0, 100000};
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));

    unsigned char buffer[4096];
    size_t discarded = 0;
    while (discarded < 1024 * 1024)
    {
        ssize_t amount = recv(client, buffer, sizeof(buffer), 0);
        if (amount <= 0)
            break;
        discarded += (size_t)amount;
    }
}

static int request_has_body(const char* headers, const char* separator)
{
    const char* line = headers;
    int content_length_seen = 0;
    size_t content_length = 0;

    while (line < separator)
    {
        const char* line_end = strstr(line, "\r\n");
        if (!line_end || line_end > separator)
            return -1;
        if (line_end == line)
            break;

        const char* colon = memchr(line, ':', (size_t)(line_end - line));
        if (!colon || colon == line)
            return -1;
        size_t name_length = (size_t)(colon - line);
        const char* value = colon + 1;
        while (value < line_end && (*value == ' ' || *value == '\t'))
            value++;
        const char* value_end = line_end;
        while (value_end > value && (value_end[-1] == ' ' || value_end[-1] == '\t'))
            value_end--;

        if (name_length == 14 && strncasecmp(line, "Content-Length", 14) == 0)
        {
            if (value == value_end)
                return -1;
            size_t parsed = 0;
            for (const char* cursor = value; cursor < value_end; cursor++)
            {
                if (!isdigit((unsigned char)*cursor) ||
                    parsed > (SIZE_MAX - (size_t)(*cursor - '0')) / 10)
                    return -1;
                parsed = parsed * 10 + (size_t)(*cursor - '0');
            }
            if (content_length_seen && parsed != content_length)
                return -1;
            content_length_seen = 1;
            content_length = parsed;
        }
        else if (name_length == 17 && strncasecmp(line, "Transfer-Encoding", 17) == 0)
            return 1;

        line = line_end + 2;
    }

    return content_length > 0 ? 1 : 0;
}

void* handle_client(void* arg)
{
    int client = *(int*)arg;
    free(arg);

    char client_address[128];
    get_client_address(client, client_address, sizeof(client_address));

    int conn_id = monitor_conn_open(client_address);

    if (!proxy_quiet)
    {
        printf(ORANGE_BRACKET"[CLIENT]"NOCOLOR" Подключился: %s\n", client_address);
        fflush(stdout);
    }

    char req[REQUEST_SIZE + 1] = {0};
    size_t used = 0;
    char* separator = NULL;
    while (!(separator = strstr(req, "\r\n\r\n")))
    {
        if (used == REQUEST_SIZE)
        {
            discard_pending_request_data(client);
            monitor_conn_set_state(conn_id, "ошибка запроса");
            error_response(client, "431 Request Header Fields Too Large", "Request headers are too large");
            finish_client(conn_id, client);
            return NULL;
        }

        ssize_t n = recv(client, req + used, REQUEST_SIZE - used, 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
        {
            finish_client(conn_id, client);
            return NULL;
        }
        used += (size_t)n;
        req[used] = '\0';
    }

    char* request_line_end = strstr(req, "\r\n");
    char method[16] = {0}, target[8192] = {0}, version[16] = {0}, extra;
    if (!request_line_end || request_line_end > separator)
    {
        monitor_conn_set_state(conn_id, "ошибка запроса");
        error_response(client, "400 Bad Request", "Malformed request line");
        finish_client(conn_id, client);
        return NULL;
    }
    *request_line_end = '\0';
    if (sscanf(req, "%15s %8191s %15s %c", method, target, version, &extra) != 3)
    {
        monitor_conn_set_state(conn_id, "ошибка запроса");
        error_response(client, "400 Bad Request", "Malformed request line");
        finish_client(conn_id, client);
        return NULL;
    }

    if (strcmp(version, "HTTP/1.0") != 0)
    {
        monitor_conn_set_state(conn_id, "ошибка запроса");
        error_response(client, "505 HTTP Version Not Supported", "Only HTTP/1.0 is supported");
        finish_client(conn_id, client);
        return NULL;
    }
    if (strcmp(method, "GET") != 0)
    {
        monitor_conn_set_state(conn_id, "ошибка запроса");
        error_response(client, "400 Bad Request", "Expected HTTP GET");
        finish_client(conn_id, client);
        return NULL;
    }

    Url url;
    if (parse_url(target, &url))
    {
        monitor_conn_set_state(conn_id, "ошибка URL");
        error_response(client, "400 Bad Request", "Expected absolute http:// URL");
        finish_client(conn_id, client);
        return NULL;
    }

    int has_body = request_has_body(request_line_end + 2, separator);
    if (has_body != 0)
    {
        monitor_conn_set_state(conn_id, "ошибка запроса");
        error_response(client, "400 Bad Request", "Request bodies are not supported");
        finish_client(conn_id, client);
        return NULL;
    }

    monitor_conn_set_url(conn_id, target);
    monitor_conn_set_state(conn_id, "поиск в кэше");

    if (!proxy_quiet)
    {
        printf(BLUE_BRACKET"[ORIGIN]"NOCOLOR" Для %s беру %s из кэша: ",
               client_address, url.host);
        fflush(stdout);
    }

    CacheEntry* entry = NULL;
    int is_loader = 0;
    if (cache_acquire(target, &entry, &is_loader) != 0)
    {
        monitor_conn_set_state(conn_id, "ошибка кэша");
        error_response(client, "500 Internal Server Error", "Cache allocation failed");
        finish_client(conn_id, client);
        return NULL;
    }

    if (is_loader)
    {
        LoaderTask* task = malloc(sizeof(*task));
        if (!task)
        {
            cache_fail(entry);
            cache_release(entry); // loader reference
        }
        else
        {
            task->entry = entry;
            task->url = url;
            pthread_t loader;
            if (pthread_create(&loader, NULL, origin_loader, task) == 0)
                pthread_detach(loader);
            else
            {
                free(task);
                cache_fail(entry);
                cache_release(entry); // loader reference
            }
        }
    }

    monitor_conn_set_state(conn_id, is_loader ? "загрузка с origin" : "отправка из кэша");
    unsigned char buffer[8192];
    size_t offset = 0;
    size_t sent = 0;
    int send_failed = 0;
    for (;;)
    {
        ssize_t amount = cache_read(entry, &offset, buffer, sizeof(buffer));
        if (amount < 0)
        {
            if (sent == 0)
            {
                monitor_conn_set_state(conn_id, "ошибка origin");
                error_response(client, "502 Bad Gateway", "Failed to download from origin");
            }
            break;
        }
        if (amount == 0)
            break;
        if (send_all(client, buffer, (size_t)amount) < 0)
        {
            send_failed = 1;
            break;
        }
        sent += (size_t)amount;
    }

    if (send_failed)
        monitor_conn_set_state(conn_id, "ошибка отправки клиенту");
    cache_release(entry);

    finish_client(conn_id, client);
    return NULL;
}
