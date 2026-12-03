#define _GNU_SOURCE
#include "proxy.h"

typedef struct
{
    char host[256];
    char port[16];
    char path[8192];
} Url;

typedef struct
{
    CacheEntry* entry;
    Url* url;
} DownloadArgs;

static int parse_url(const char* url, Url* out)
{
    if (strncmp(url, "http://", 7) != 0) return -1;

    const char* p = url + 7;
    const char* slash = strchr(p, '/');
    const char* end = slash ? slash : p + strlen(p);
    const char* colon = memchr(p, ':', (size_t)(end - p));

    size_t host_len = (size_t)((colon ? colon : end) - p);
    if (!host_len || host_len >= sizeof(out->host)) return -1;
    memcpy(out->host, p, host_len);
    out->host[host_len] = '\0';

    strcpy(out->port, "80");
    if (colon)
    {
        size_t len = (size_t)(end - colon - 1);
        if (!len || len >= sizeof(out->port)) return -1;
        memcpy(out->port, colon + 1, len);
        out->port[len] = '\0';
    }

    snprintf(out->path, sizeof(out->path), "%s", slash ? slash : "/");
    return 0;
}

static void send_error(int fd, const char* status, const char* message)
{
    char response[512];
    int n = snprintf(response, sizeof(response),
                     "HTTP/1.0 %s\r\nContent-Type: text/plain\r\n"
                     "Content-Length: %zu\r\nConnection: close\r\n\r\n%s\n",
                     status, strlen(message) + 1, message);
    send(fd, response, (size_t)n, 0);
}

static void* download_thread(void* arg)
{
    DownloadArgs* a = arg;
    CacheEntry* entry = a->entry;
    Url* url = a->url;
    free(a);

    int origin = connect_to_host(url->host, url->port);
    if (origin < 0)
    {
        cache_finish(entry, 1);
        free(url);
        return NULL;
    }

    char request[9000];
    int n = snprintf(request, sizeof(request),
                     "GET %s HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n",
                     url->path, url->host);

    if (send(origin, request, (size_t)n, 0) < 0)
    {
        close(origin);
        cache_finish(entry, 1);
        free(url);
        return NULL;
    }

    unsigned char buffer[8192];
    ssize_t received;
    while ((received = recv(origin, buffer, sizeof(buffer), 0)) > 0)
        cache_append(entry, buffer, (size_t)received);

    close(origin);
    cache_finish(entry, received < 0);
    free(url);
    return NULL;
}

static int stream_entry(int client, CacheEntry* entry)
{
    size_t offset = 0;
    for (;;)
    {
        unsigned char* copy;
        size_t count;
        int done, failed;

        if (cache_copy_next(entry, &offset, &copy, &count, &done, &failed) < 0)
            return -1;

        size_t pos = 0;
        while (pos < count)
        {
            ssize_t n = send(client, copy + pos, count - pos, 0);
            if (n <= 0)
            {
                free(copy);
                return -1;
            }
            pos += (size_t)n;
        }
        free(copy);

        if (done) return failed ? -1 : 0;
    }
}

void* handle_client(void* arg)
{
    int client = *(int*)arg;
    free(arg);

    char request[REQUEST_SIZE];
    size_t used = 0;

    /* Read request headers. */
    while (used < sizeof(request) - 1)
    {
        ssize_t n = recv(client, request + used, sizeof(request) - 1 - used, 0);
        if (n <= 0)
        {
            close(client);
            return NULL;
        }
        used += (size_t)n;
        request[used] = '\0';
        if (strstr(request, "\r\n\r\n")) break;
    }

    char method[16], target[8192], version[16];
    if (sscanf(request, "%15s %8191s %15s", method, target, version) != 3)
    {
        send_error(client, "400 Bad Request", "Invalid request");
        close(client);
        return NULL;
    }

    if (strcmp(method, "GET") != 0)
    {
        send_error(client, "501 Not Implemented", "Only GET is supported");
        close(client);
        return NULL;
    }

    Url* url = calloc(1, sizeof(*url));
    if (!url || parse_url(target, url) < 0)
    {
        free(url);
        send_error(client, "400 Bad Request", "Use an absolute http:// URL");
        close(client);
        return NULL;
    }

    char key[9000];
    snprintf(key, sizeof(key), "%s:%s%s", url->host, url->port, url->path);

    int created = 0;
    CacheEntry* entry = cache_get_or_create(key, &created);
    if (!entry)
    {
        free(url);
        send_error(client, "500 Internal Server Error", "Cache allocation failed");
        close(client);
        return NULL;
    }

    if (created)
    {
        DownloadArgs* a = malloc(sizeof(*a));
        if (!a)
        {
            cache_finish(entry, 1);
            free(url);
        }
        else
        {
            a->entry = entry;
            a->url = url;
            pthread_t thread;
            if (pthread_create(&thread, NULL, download_thread, a) != 0)
            {
                free(a);
                free(url);
                cache_finish(entry, 1);
            }
            else
            {
                pthread_detach(thread);
            }
        }
    }
    else
    {
        free(url);
    }

    stream_entry(client, entry);
    close(client);
    return NULL;
}
