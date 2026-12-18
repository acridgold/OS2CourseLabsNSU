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
    struct CacheEntry* next;
} CacheEntry;

const CacheEntry* cache_get(const char* key);
void cache_put(const char* key, const void* data, size_t size);

void* handle_client(void* arg);
