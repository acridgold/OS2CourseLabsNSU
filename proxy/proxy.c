#include "proxy.h"

#define RED "\033[31m"
#define GREEN "\033[32m"
#define ORANGE_BRACKET "\033[43m"
#define BLUE_BRACKET "\033[44m"
#define NOCOLOR "\033[0m"


typedef struct
{
    char host[256], port[16], path[8192];
} Url;

static int send_all(int fd, const char* data, size_t size)
{
    while (size)
    {
        ssize_t n = send(fd, data, size, 0);
        if (n <= 0) return -1;
        data += n;
        size -= (size_t)n;
    }
    return 0;
}

static int parse_url(const char* s, Url* u)
{
    if (strncmp(s, "http://", 7)) return -1;
    const char* host = s + 7;
    const char* slash = strchr(host, '/');
    const char* end = slash ? slash : host + strlen(host);
    const char* colon = memchr(host, ':', (size_t)(end - host));
    size_t n = (size_t)((colon ? colon : end) - host);
    if (!n || n >= sizeof(u->host)) return -1;
    memcpy(u->host, host, n);
    u->host[n] = '\0';
    strcpy(u->port, "80");

    if (colon)
    {
        n = (size_t)(end - colon - 1);
        if (!n || n >= sizeof(u->port)) return -1;
        memcpy(u->port, colon + 1, n);
        u->port[n] = '\0';
    }
    snprintf(u->path, sizeof(u->path), "%s", slash ? slash : "/");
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

static int parse_content_length(const char* headers, size_t len, size_t* content_length)
{
    const char* p = strstr(headers, "\r\n");
    if (!p) return 0;
    p += 2;

    while (p < headers + len)
    {
        const char* eol = strstr(p, "\r\n");
        if (!eol || eol == p) return 0;

        if (eol - p >= 15 && strncasecmp(p, "Content-Length:", 15) == 0)
        {
            const char* v = p + 15;
            while (v < eol && (*v == ' ' || *v == '\t')) v++;
            if (v == eol) return -1;

            size_t value = 0;
            for (; v < eol; v++)
            {
                if (*v < '0' || *v > '9') return -1;
                value = value * 10 + (size_t)(*v - '0');
            }
            *content_length = value;
            return 1;
        }
        p = eol + 2;
    }
    return 0;
}

static int download(const Url* url, CacheEntry* entry)
{
    printf(BLUE_BRACKET"[ORIGIN]"NOCOLOR" Подключаюсь к %s:%s\n",
           url->host, url->port);
    fflush(stdout);

    int origin = connect_origin(url->host, url->port);
    if (origin < 0) return -1;

    printf(BLUE_BRACKET"[ORIGIN]"NOCOLOR" Соединение установлено: %s:%s\n",
           url->host, url->port);
    fflush(stdout);

    char request[9000];
    int n = snprintf(request, sizeof(request),
                     "GET %s HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n",
                     url->path, url->host);
    if (n < 0 || send_all(origin, request, (size_t)n) < 0)
    {
        close(origin);
        return -1;
    }

    char headers[16384];
    size_t headers_size = 0;
    headers[0] = '\0';
    size_t content_length = 0;
    size_t header_len = 0;
    size_t body_received = 0;
    size_t total_received = 0;
    int have_header = 0;
    int has_content_length = 0;

    char buffer[8192];
    ssize_t got;
    while ((got = recv(origin, buffer, sizeof(buffer), 0)) > 0)
    {
        size_t chunk = (size_t)got;

        if (!have_header)
        {
            if (headers_size + chunk >= sizeof(headers))
            {
                close(origin);
                return -1;
            }

            memcpy(headers + headers_size, buffer, chunk);
            headers_size += chunk;
            headers[headers_size] = '\0';

            char* sep = strstr(headers, "\r\n\r\n");
            if (!sep)
            {
                total_received += chunk;
                continue;
            }

            header_len = (size_t)(sep - headers) + 4;
            int parsed = parse_content_length(headers, header_len, &content_length);
            if (parsed < 0)
            {
                close(origin);
                return -1;
            }
            has_content_length = parsed;
            have_header = 1;

            if (has_content_length)
            {
                if (content_length > MAX_CACHE_SIZE - header_len)
                {
                    close(origin);
                    return -1;
                }
                cache_reserve(entry, header_len + content_length);
            }
            else
            {
                cache_reserve(entry, header_len + 8192);
            }

            cache_append(entry, headers, header_len);

            size_t header_in_current = header_len > total_received
                                           ? header_len - total_received
                                           : 0;
            size_t body_part = chunk - header_in_current;

            if (body_part > 0)
            {
                if (has_content_length && body_part > content_length)
                    body_part = content_length;
                cache_append(entry, buffer + header_in_current, body_part);
                body_received = body_part;
            }

            total_received += chunk;

            if (has_content_length && body_received == content_length)
                break;
            continue;
        }

        size_t append_size = chunk;
        if (has_content_length)
        {
            size_t remaining = content_length - body_received;
            if (append_size > remaining)
                append_size = remaining;
            body_received += append_size;
        }

        cache_append(entry, buffer, append_size);
        total_received += chunk;

        if (has_content_length && body_received == content_length)
            break;
    }

    close(origin);

    if (got < 0 || !have_header)
        return -1;
    if (has_content_length && body_received != content_length)
        return -1;
    return 0;
}

static void* download_thread(void* arg)
{
    CacheEntry* entry = arg;
    Url url;
    int ok = parse_url(entry->key, &url) == 0 && download(&url, entry) == 0;
    cache_finish(entry, !ok);
    return NULL;
}

static void error_response(int fd, const char* status, const char* message)
{
    char buf[512];
    int n = snprintf(buf, sizeof(buf),
                     "HTTP/1.0 %s\r\nContent-Type: text/plain\r\n"
                     "Content-Length: %zu\r\nConnection: close\r\n\r\n%s\n",
                     status, strlen(message) + 1, message);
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

void* handle_client(void* arg)
{
    int client = *(int*)arg;
    free(arg);

    char client_address[128];
    get_client_address(client, client_address, sizeof(client_address));

    printf(ORANGE_BRACKET"[CLIENT]"NOCOLOR" Подключился: %s\n", client_address);
    fflush(stdout);

    char req[16384] = {0};
    size_t used = 0;

    // Получаем заголовки
    while (used < sizeof(req) - 1)
    {
        ssize_t n = recv(client, req + used, sizeof(req) - 1 - used, 0);
        if (n <= 0)
        {
            close(client);
            return NULL;
        }
        used += (size_t)n;
        req[used] = '\0';
        if (strstr(req, "\r\n\r\n")) break;
    }

    char method[16], target[8192], version[16];
    if (sscanf(req, "%15s %8191s %15s", method, target, version) != 3 ||
        strcmp(method, "GET"))
    {
        error_response(client, "400 Bad Request", "Expected HTTP GET");
        close(client);
        return NULL;
    }

    Url url;
    if (parse_url(target, &url))
    {
        error_response(client, "400 Bad Request", "Expected absolute http:// URL");
        close(client);
        return NULL;
    }

    printf(BLUE_BRACKET"[ORIGIN]"NOCOLOR" Для %s беру %s из кэша: ",
           client_address, url.host);
    fflush(stdout);

    int created = 0;
    CacheEntry* entry = cache_get_or_create(target, &created);
    if (!entry)
    {
        error_response(client, "500 Internal Server Error", "Cache allocation failed");
        close(client);
        return NULL;
    }

    if (created)
    {
        printf(RED"новый запрос - загружаю"NOCOLOR"\n");
        fflush(stdout);
        pthread_t thread;
        if (pthread_create(&thread, NULL, download_thread, entry) == 0)
            pthread_detach(thread);
        else
            cache_finish(entry, 1);
    }
    else
    {
        printf(GREEN"нашел"NOCOLOR"\n");
        fflush(stdout);
    }

    size_t offset = 0;
    size_t sent = 0;
    while (1)
    {
        unsigned char* copy = NULL;
        size_t copy_size = 0;
        int done = 0;
        int failed = 0;

        if (cache_copy_next(entry, &offset, &copy, &copy_size, &done, &failed) < 0)
        {
            if (sent == 0)
                error_response(client, "500 Internal Server Error", "Cache allocation failed");
            break;
        }

        if (copy_size > 0)
        {
            int result = send_all(client, (const char*)copy, copy_size);
            free(copy);
            if (result < 0)
                break;
            sent += copy_size;
        }

        if (done)
        {
            if (failed && sent == 0)
                error_response(client, "502 Bad Gateway", "Failed to download from origin");
            break;
        }
    }

    close(client);
    return NULL;
}
