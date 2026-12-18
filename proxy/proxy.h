#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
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
    pthread_rwlock_t rwlock;
    struct CacheEntry* next;
} CacheEntry;

// Возвращает 1 при попадании, 0 при промахе, -1 при ошибке выделения памяти.
int cache_get(const char* key, unsigned char** data, size_t* size);

void cache_put(const char* key, const void* data, size_t size);

void* handle_client(void* arg);
