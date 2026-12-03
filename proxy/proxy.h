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
    size_t capacity;

    int done;
    int failed;

    pthread_cond_t changed;

    struct CacheEntry* next;
} CacheEntry;

int cache_copy_next(
    CacheEntry* entry,
    size_t* offset,
    unsigned char** copy,
    size_t* copy_size,
    int* done,
    int* failed
);

extern CacheEntry* cache;
extern pthread_mutex_t cache_mutex;

CacheEntry* cache_get_or_create(const char* key, int* created);

void cache_append(CacheEntry* entry, const void* data, size_t size);

void cache_finish(CacheEntry* entry, int failed);


int connect_to_host(const char* host, const char* port);

void* handle_client(void* arg);
