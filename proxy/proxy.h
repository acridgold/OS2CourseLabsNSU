#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <netdb.h>
#include <arpa/inet.h>

#define REQUEST_SIZE 16384

typedef struct CacheEntry
{
    char* key;
    unsigned char* data;
    size_t size;
    size_t capacity;
    int state;
    size_t references;
    pthread_mutex_t mutex;
    pthread_cond_t changed;
    struct CacheEntry* next;
} CacheEntry;

// Возвращает 1 при попадании, 0 при промахе, -1 при ошибке выделения памяти.
int cache_get(const char* key, unsigned char** data, size_t* size);

void cache_put(const char* key, const void* data, size_t size);

// Новая запись получает ссылку клиента и ссылку для origin-loader.
int cache_acquire(const char* key, CacheEntry** entry, int* is_loader);
int cache_append(CacheEntry* entry, const void* data, size_t size);
void cache_complete(CacheEntry* entry);
void cache_fail(CacheEntry* entry);
ssize_t cache_read(CacheEntry* entry, size_t* offset, void* buffer, size_t capacity);
void cache_release(CacheEntry* entry);

void* handle_client(void* arg);

extern int proxy_quiet;
