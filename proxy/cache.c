#include "proxy.h"

static CacheEntry* cache = NULL;
static pthread_mutex_t cache_mutex = PTHREAD_MUTEX_INITIALIZER;

const CacheEntry* cache_get(const char* key)
{
    pthread_mutex_lock(&cache_mutex);

    for (CacheEntry* cur = cache; cur; cur = cur->next)
    {
        if (strcmp(cur->key, key) == 0)
        {
            pthread_mutex_unlock(&cache_mutex);
            return cur;
        }
    }

    pthread_mutex_unlock(&cache_mutex);
    return NULL;
}

void cache_put(const char* key, const void* data, size_t size)
{
    pthread_mutex_lock(&cache_mutex);

    for (CacheEntry* cur = cache; cur; cur = cur->next)
    {
        if (strcmp(cur->key, key) == 0)
        {
            pthread_mutex_unlock(&cache_mutex);
            return;
        }
    }

    CacheEntry* entry = calloc(1, sizeof(*entry));
    if (!entry)
    {
        pthread_mutex_unlock(&cache_mutex);
        return;
    }

    entry->key = strdup(key);
    if (size > 0)
        entry->data = malloc(size);

    if (!entry->key || (size > 0 && !entry->data))
    {
        free(entry->key);
        free(entry->data);
        free(entry);
        pthread_mutex_unlock(&cache_mutex);
        return;
    }

    if (size > 0)
        memcpy(entry->data, data, size);

    entry->size = size;
    entry->next = cache;
    cache = entry;

    pthread_mutex_unlock(&cache_mutex);
}
