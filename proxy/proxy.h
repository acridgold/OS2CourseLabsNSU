#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdint.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <netdb.h>
#include <arpa/inet.h>

#define REQUEST_SIZE 16384
#define CACHE_CHUNK_SIZE (64 * 1024)
#define MAX_CACHE_SIZE (10ULL * 1024ULL * 1024ULL * 1024ULL)

typedef struct CacheWaiter
{
    sem_t sem;
    struct CacheWaiter* next;
} CacheWaiter;

typedef struct CacheEntry
{
    char* key;
    unsigned char* data;
    size_t size;
    size_t capacity;
    int done;
    int failed;
    pthread_rwlock_t rwlock;
    CacheWaiter* waiters;
    struct CacheEntry* next;
} CacheEntry;

CacheEntry* cache_get_or_create(const char* key, int* created);

void cache_reserve(CacheEntry* entry, size_t capacity);

void cache_append(CacheEntry* entry, const void* data, size_t size);

void cache_finish(CacheEntry* entry, int failed);

int cache_copy_next(
    CacheEntry* entry,
    size_t* offset,
    unsigned char** copy,
    size_t* copy_size,
    int* done,
    int* failed);

void* handle_client(void* arg);
