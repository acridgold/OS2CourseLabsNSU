#include "proxy.h"

CacheEntry* cache = NULL;
pthread_mutex_t cache_mutex = PTHREAD_MUTEX_INITIALIZER;

CacheEntry* cache_get_or_create(const char* key, int* created)
{
    pthread_mutex_lock(&cache_mutex);

    for (CacheEntry* cur_node = cache; cur_node; cur_node = cur_node->next)
    {
        if (strcmp(cur_node->key, key) == 0)
        {
            *created = 0;
            pthread_mutex_unlock(&cache_mutex);
            return cur_node;
        }
    }

    CacheEntry* cur_node = calloc(1, sizeof(*cur_node));
    if (!cur_node)
    {
        pthread_mutex_unlock(&cache_mutex);
        return NULL;
    }

    cur_node->key = strdup(key);
    if (!cur_node->key)
    {
        free(cur_node);
        pthread_mutex_unlock(&cache_mutex);
        return NULL;
    }

    pthread_cond_init(&cur_node->changed, NULL);

    cur_node->next = cache;
    cache = cur_node;

    *created = 1;

    pthread_mutex_unlock(&cache_mutex);
    return cur_node;
}

void cache_append(CacheEntry* entry, const void* data, size_t size)
{
    pthread_mutex_lock(&cache_mutex);

    if (entry->size + size > entry->capacity)
    {
        size_t capacity = entry->capacity ? entry->capacity * 2 : 8192;

        while (capacity < entry->size + size)
            capacity *= 2;

        unsigned char* tmp = realloc(entry->data, capacity);

        if (!tmp)
        {
            entry->failed = 1;
            entry->done = 1;
            pthread_cond_broadcast(&entry->changed);
            pthread_mutex_unlock(&cache_mutex);
            return;
        }

        entry->data = tmp;
        entry->capacity = capacity;
    }

    memcpy(entry->data + entry->size, data, size);
    entry->size += size;

    pthread_cond_broadcast(&entry->changed);
    pthread_mutex_unlock(&cache_mutex);
}

void cache_finish(CacheEntry* entry, int failed)
{
    pthread_mutex_lock(&cache_mutex);

    entry->failed |= failed;
    entry->done = 1;

    if (entry->failed)
    {
        CacheEntry** link = &cache;
        while (*link && *link != entry)
            link = &(*link)->next;
        if (*link == entry)
            *link = entry->next;
    }

    pthread_cond_broadcast(&entry->changed);
    pthread_mutex_unlock(&cache_mutex);
}

int cache_copy_next(
    CacheEntry* entry,
    size_t* offset,
    unsigned char** copy,
    size_t* copy_size,
    int* done,
    int* failed)
{
    pthread_mutex_lock(&cache_mutex);

    while (*offset == entry->size && !entry->done)
        pthread_cond_wait(&entry->changed, &cache_mutex);

    *copy_size = entry->size - *offset;
    *copy = NULL;

    if (*copy_size > 0)
    {
        *copy = malloc(*copy_size);

        if (!*copy)
        {
            pthread_mutex_unlock(&cache_mutex);
            return -1;
        }

        memcpy(*copy, entry->data + *offset, *copy_size);
        *offset += *copy_size;
    }

    *done = entry->done;
    *failed = entry->failed;

    pthread_mutex_unlock(&cache_mutex);
    return 0;
}
