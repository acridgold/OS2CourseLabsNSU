#include "proxy.h"

static CacheEntry* cache = NULL;
static pthread_mutex_t cache_mutex = PTHREAD_MUTEX_INITIALIZER;

int cache_get(const char* key, unsigned char** data, size_t* size)
{
    pthread_mutex_lock(&cache_mutex);

    CacheEntry* cur = cache;
    while (cur && strcmp(cur->key, key) != 0)
        cur = cur->next;

    if (!cur)
    {
        pthread_mutex_unlock(&cache_mutex);
        return 0;
    }

    pthread_rwlock_rdlock(&cur->rwlock);
    pthread_mutex_unlock(&cache_mutex);

    unsigned char* copy = NULL;
    if (cur->size > 0)
    {
        copy = malloc(cur->size);
        if (!copy)
        {
            pthread_rwlock_unlock(&cur->rwlock);
            return -1;
        }
        memcpy(copy, cur->data, cur->size);
    }

    *data = copy;
    *size = cur->size;

    pthread_rwlock_unlock(&cur->rwlock);
    return 1;
}

void cache_put(const char* key, const void* data, size_t size)
{
    CacheEntry* entry = calloc(1, sizeof(*entry));
    if (!entry)
        return;

    entry->key = strdup(key);
    if (size > 0)
        entry->data = malloc(size);

    if (!entry->key || (size > 0 && !entry->data))
    {
        free(entry->key);
        free(entry->data);
        free(entry);
        return;
    }

    if (size > 0)
        memcpy(entry->data, data, size);

    entry->size = size;
    if (pthread_rwlock_init(&entry->rwlock, NULL) != 0)
    {
        free(entry->key);
        free(entry->data);
        free(entry);
        return;
    }

    pthread_mutex_lock(&cache_mutex);

    CacheEntry* cur = cache;
    while (cur && strcmp(cur->key, key) != 0)
        cur = cur->next;

    if (cur)
    {
        pthread_rwlock_wrlock(&cur->rwlock);
        unsigned char* old_data = cur->data;
        cur->data = entry->data;
        cur->size = entry->size;
        pthread_rwlock_unlock(&cur->rwlock);

        pthread_mutex_unlock(&cache_mutex);

        free(old_data);
        free(entry->key);
        free(entry);
        return;
    }

    entry->next = cache;
    cache = entry;

    pthread_mutex_unlock(&cache_mutex);
}
