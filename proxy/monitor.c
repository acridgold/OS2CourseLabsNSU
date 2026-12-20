#include "monitor.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct MonitorConnNode
{
    int id;
    char client[128];
    char url[8192];
    char state[64];
    time_t started;
    struct MonitorConnNode* next;
} MonitorConnNode;

typedef struct MonitorCacheNode
{
    char* key;
    size_t size;
    struct MonitorCacheNode* next;
} MonitorCacheNode;

static pthread_mutex_t monitor_mutex = PTHREAD_MUTEX_INITIALIZER;
static MonitorConnNode* conns = NULL;
static MonitorCacheNode* cache_items = NULL;
static int next_conn_id = 1;

int monitor_conn_open(const char* client)
{
    MonitorConnNode* node = calloc(1, sizeof(*node));
    if (!node)
        return -1;

    node->started = time(NULL);
    snprintf(node->client, sizeof(node->client), "%s", client);
    snprintf(node->state, sizeof(node->state), "подключен");

    pthread_mutex_lock(&monitor_mutex);
    node->id = next_conn_id++;
    node->next = conns;
    conns = node;
    pthread_mutex_unlock(&monitor_mutex);

    return node->id;
}

void monitor_conn_set_url(int id, const char* url)
{
    if (id < 0)
        return;

    pthread_mutex_lock(&monitor_mutex);
    for (MonitorConnNode* cur = conns; cur; cur = cur->next)
    {
        if (cur->id == id)
        {
            snprintf(cur->url, sizeof(cur->url), "%s", url);
            break;
        }
    }
    pthread_mutex_unlock(&monitor_mutex);
}

void monitor_conn_set_state(int id, const char* state)
{
    if (id < 0)
        return;

    pthread_mutex_lock(&monitor_mutex);
    for (MonitorConnNode* cur = conns; cur; cur = cur->next)
    {
        if (cur->id == id)
        {
            snprintf(cur->state, sizeof(cur->state), "%s", state);
            break;
        }
    }
    pthread_mutex_unlock(&monitor_mutex);
}

void monitor_conn_close(int id)
{
    if (id < 0)
        return;

    pthread_mutex_lock(&monitor_mutex);
    MonitorConnNode** link = &conns;
    while (*link)
    {
        if ((*link)->id == id)
        {
            MonitorConnNode* tmp = *link;
            *link = tmp->next;
            free(tmp);
            break;
        }
        link = &(*link)->next;
    }
    pthread_mutex_unlock(&monitor_mutex);
}

void monitor_cache_put(const char* key, size_t size)
{
    pthread_mutex_lock(&monitor_mutex);

    for (MonitorCacheNode* cur = cache_items; cur; cur = cur->next)
    {
        if (strcmp(cur->key, key) == 0)
        {
            cur->size = size;
            pthread_mutex_unlock(&monitor_mutex);
            return;
        }
    }

    MonitorCacheNode* node = calloc(1, sizeof(*node));
    if (!node)
    {
        pthread_mutex_unlock(&monitor_mutex);
        return;
    }

    node->key = strdup(key);
    if (!node->key)
    {
        free(node);
        pthread_mutex_unlock(&monitor_mutex);
        return;
    }

    node->size = size;
    node->next = cache_items;
    cache_items = node;

    pthread_mutex_unlock(&monitor_mutex);
}

MonitorConnection* monitor_connections_snapshot(size_t* count)
{
    pthread_mutex_lock(&monitor_mutex);

    size_t n = 0;
    for (MonitorConnNode* cur = conns; cur; cur = cur->next)
        n++;

    *count = n;
    if (n == 0)
    {
        pthread_mutex_unlock(&monitor_mutex);
        return NULL;
    }

    MonitorConnection* result = calloc(n, sizeof(*result));
    if (!result)
    {
        *count = 0;
        pthread_mutex_unlock(&monitor_mutex);
        return NULL;
    }

    size_t i = 0;
    for (MonitorConnNode* cur = conns; cur; cur = cur->next, i++)
    {
        result[i].id = cur->id;
        snprintf(result[i].client, sizeof(result[i].client), "%s", cur->client);
        snprintf(result[i].url, sizeof(result[i].url), "%s", cur->url);
        snprintf(result[i].state, sizeof(result[i].state), "%s", cur->state);
        result[i].started = cur->started;
    }

    pthread_mutex_unlock(&monitor_mutex);
    return result;
}

void monitor_connections_free(MonitorConnection* items)
{
    free(items);
}

MonitorCacheItem* monitor_cache_snapshot(size_t* count)
{
    pthread_mutex_lock(&monitor_mutex);

    size_t n = 0;
    for (MonitorCacheNode* cur = cache_items; cur; cur = cur->next)
        n++;

    *count = n;
    if (n == 0)
    {
        pthread_mutex_unlock(&monitor_mutex);
        return NULL;
    }

    MonitorCacheItem* result = calloc(n, sizeof(*result));
    if (!result)
    {
        *count = 0;
        pthread_mutex_unlock(&monitor_mutex);
        return NULL;
    }

    size_t i = 0;
    for (MonitorCacheNode* cur = cache_items; cur; cur = cur->next, i++)
    {
        result[i].key = strdup(cur->key);
        result[i].size = cur->size;
        if (!result[i].key)
        {
            for (size_t j = 0; j < i; j++)
                free(result[j].key);
            free(result);
            *count = 0;
            pthread_mutex_unlock(&monitor_mutex);
            return NULL;
        }
    }

    pthread_mutex_unlock(&monitor_mutex);
    return result;
}

void monitor_cache_free(MonitorCacheItem* items, size_t count)
{
    if (!items)
        return;
    for (size_t i = 0; i < count; i++)
        free(items[i].key);
    free(items);
}
