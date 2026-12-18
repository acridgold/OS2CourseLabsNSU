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

static int download(const Url* url, unsigned char** out_data, size_t* out_size)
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

    size_t capacity = 8192;
    size_t size = 0;
    unsigned char* data = malloc(capacity);
    if (!data)
    {
        close(origin);
        return -1;
    }

    char buffer[8192];
    ssize_t got;
    while ((got = recv(origin, buffer, sizeof(buffer), 0)) > 0)
    {
        size_t need = size + (size_t)got;
        if (need > capacity)
        {
            while (capacity < need)
                capacity *= 2;

            unsigned char* tmp = realloc(data, capacity);
            if (!tmp)
            {
                free(data);
                close(origin);
                return -1;
            }
            data = tmp;
        }

        memcpy(data + size, buffer, (size_t)got);
        size += (size_t)got;
    }

    close(origin);

    if (got < 0)
    {
        free(data);
        return -1;
    }

    *out_data = data;
    *out_size = size;
    return 0;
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

    unsigned char* data = NULL;
    size_t size = 0;
    int found = cache_get(target, &data, &size);

    if (found < 0)
    {
        error_response(client, "500 Internal Server Error", "Cache allocation failed");
        close(client);
        return NULL;
    }

    if (found)
    {
        printf(GREEN"нашел"NOCOLOR"\n");
        fflush(stdout);
        send_all(client, (const char*)data, size);
        free(data);
        close(client);
        return NULL;
    }

    printf(RED"новый запрос - загружаю"NOCOLOR"\n");
    fflush(stdout);

    if (download(&url, &data, &size) < 0)
    {
        error_response(client, "502 Bad Gateway", "Failed to download from origin");
        close(client);
        return NULL;
    }

    cache_put(target, data, size);
    send_all(client, (const char*)data, size);
    free(data);

    close(client);
    return NULL;
}
