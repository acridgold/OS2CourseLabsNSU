#pragma once

#include <stddef.h>
#include <time.h>

typedef struct
{
    int id;
    char client[128];
    char url[8192];
    char state[64];
    time_t started;
} MonitorConnection;

typedef struct
{
    char* key;
    size_t size;
} MonitorCacheItem;

int monitor_conn_open(const char* client);
void monitor_conn_set_url(int id, const char* url);
void monitor_conn_set_state(int id, const char* state);
void monitor_conn_close(int id);

void monitor_cache_put(const char* key, size_t size);

MonitorConnection* monitor_connections_snapshot(size_t* count);
void monitor_connections_free(MonitorConnection* items);

MonitorCacheItem* monitor_cache_snapshot(size_t* count);
void monitor_cache_free(MonitorCacheItem* items, size_t count);
