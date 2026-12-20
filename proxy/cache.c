#include "proxy.h"
#include "monitor.h"

#include <limits.h>

#define CACHE_LOADING 0
#define CACHE_COMPLETE 1
#define CACHE_FAILED 2

static CacheEntry* cache = NULL;
static pthread_mutex_t cache_mutex = PTHREAD_MUTEX_INITIALIZER;

static void destroy_entry(CacheEntry* entry)
{
    pthread_cond_destroy(&entry->changed);
    pthread_mutex_destroy(&entry->mutex);
    free(entry->key);
    free(entry->data);
    free(entry);
}

static CacheEntry* create_entry(const char* key)
{
    CacheEntry* entry = calloc(1, sizeof(*entry));
    if (!entry)
        return NULL;

    entry->key = strdup(key);
    if (!entry->key || pthread_mutex_init(&entry->mutex, NULL) != 0)
    {
        free(entry->key);
        free(entry);
        return NULL;
    }

    if (pthread_cond_init(&entry->changed, NULL) != 0)
    {
        pthread_mutex_destroy(&entry->mutex);
        free(entry->key);
        free(entry);
        return NULL;
    }

    entry->state = CACHE_LOADING;
    return entry;
}

int cache_acquire(const char* key, CacheEntry** result, int* is_loader)
{
    pthread_mutex_lock(&cache_mutex);
    for (CacheEntry* cur = cache; cur; cur = cur->next)
    {
        if (strcmp(cur->key, key) == 0)
        {
            cur->references++;
            pthread_mutex_unlock(&cache_mutex);
            *result = cur;
            *is_loader = 0;
            return 0;
        }
    }
    pthread_mutex_unlock(&cache_mutex);

    CacheEntry* candidate = create_entry(key);
    if (!candidate)
        return -1;

    pthread_mutex_lock(&cache_mutex);
    for (CacheEntry* cur = cache; cur; cur = cur->next)
    {
        if (strcmp(cur->key, key) == 0)
        {
            cur->references++;
            pthread_mutex_unlock(&cache_mutex);
            destroy_entry(candidate);
            *result = cur;
            *is_loader = 0;
            return 0;
        }
    }

    candidate->references = 2; // Один владелец — клиент, второй — loader.
    candidate->next = cache;
    cache = candidate;
    pthread_mutex_unlock(&cache_mutex);

    *result = candidate;
    *is_loader = 1;
    return 0;
}

int cache_append(CacheEntry* entry, const void* data, size_t size)
{
    pthread_mutex_lock(&entry->mutex);
    if (entry->state != CACHE_LOADING || size > SIZE_MAX - entry->size)
    {
        pthread_mutex_unlock(&entry->mutex);
        return -1;
    }

    size_t required = entry->size + size;
    if (required > entry->capacity)
    {
        size_t capacity = entry->capacity ? entry->capacity : 8192;
        while (capacity < required)
        {
            if (capacity > SIZE_MAX / 2)
            {
                capacity = required;
                break;
            }
            capacity *= 2;
        }

        unsigned char* resized = realloc(entry->data, capacity);
        if (!resized)
        {
            pthread_mutex_unlock(&entry->mutex);
            return -1;
        }
        entry->data = resized;
        entry->capacity = capacity;
    }

    if (size > 0)
        memcpy(entry->data + entry->size, data, size);
    entry->size = required;
    pthread_cond_broadcast(&entry->changed);
    pthread_mutex_unlock(&entry->mutex);
    return 0;
}

void cache_complete(CacheEntry* entry)
{
    size_t size;
    pthread_mutex_lock(&entry->mutex);
    if (entry->state != CACHE_LOADING)
    {
        pthread_mutex_unlock(&entry->mutex);
        return;
    }
    entry->state = CACHE_COMPLETE;
    size = entry->size;
    pthread_cond_broadcast(&entry->changed);
    pthread_mutex_unlock(&entry->mutex);

    monitor_cache_put(entry->key, size);
}

void cache_fail(CacheEntry* entry)
{
    pthread_mutex_lock(&cache_mutex);
    CacheEntry** link = &cache;
    while (*link && *link != entry)
        link = &(*link)->next;
    if (*link == entry)
        *link = entry->next;

    pthread_mutex_lock(&entry->mutex);
    if (entry->state == CACHE_LOADING)
    {
        entry->state = CACHE_FAILED;
        pthread_cond_broadcast(&entry->changed);
    }
    pthread_mutex_unlock(&entry->mutex);
    pthread_mutex_unlock(&cache_mutex);
}

ssize_t cache_read(CacheEntry* entry, size_t* offset, void* buffer, size_t capacity)
{
    pthread_mutex_lock(&entry->mutex);
    while (*offset >= entry->size && entry->state == CACHE_LOADING)
        pthread_cond_wait(&entry->changed, &entry->mutex);

    if (*offset < entry->size)
    {
        size_t available = entry->size - *offset;
        size_t amount = available < capacity ? available : capacity;
        memcpy(buffer, entry->data + *offset, amount);
        *offset += amount;
        pthread_mutex_unlock(&entry->mutex);
        return (ssize_t)amount;
    }

    int failed = entry->state == CACHE_FAILED;
    pthread_mutex_unlock(&entry->mutex);
    return failed ? -1 : 0;
}

void cache_release(CacheEntry* entry)
{
    int should_destroy = 0;
    pthread_mutex_lock(&cache_mutex);
    if (entry->references > 0)
        entry->references--;
    if (entry->references == 0)
    {
        pthread_mutex_lock(&entry->mutex);
        should_destroy = entry->state == CACHE_FAILED;
        pthread_mutex_unlock(&entry->mutex);
    }
    pthread_mutex_unlock(&cache_mutex);

    if (should_destroy)
        destroy_entry(entry);
}

int cache_get(const char* key, unsigned char** data, size_t* size)
{
    CacheEntry* entry = NULL;
    int is_loader = 0;
    if (cache_acquire(key, &entry, &is_loader) != 0)
        return -1;

    if (is_loader)
    {
        cache_fail(entry);
        cache_release(entry); // loader reference
        cache_release(entry); // caller reference
        return 0;
    }

    pthread_mutex_lock(&entry->mutex);
    if (entry->state != CACHE_COMPLETE)
    {
        pthread_mutex_unlock(&entry->mutex);
        cache_release(entry);
        return 0;
    }

    unsigned char* copy = NULL;
    if (entry->size > 0)
    {
        copy = malloc(entry->size);
        if (!copy)
        {
            pthread_mutex_unlock(&entry->mutex);
            cache_release(entry);
            return -1;
        }
        memcpy(copy, entry->data, entry->size);
    }
    *size = entry->size;
    *data = copy;
    pthread_mutex_unlock(&entry->mutex);
    cache_release(entry);
    return 1;
}

void cache_put(const char* key, const void* data, size_t size)
{
    CacheEntry* entry = NULL;
    int is_loader = 0;
    if (cache_acquire(key, &entry, &is_loader) != 0)
        return;

    if (is_loader)
    {
        if (cache_append(entry, data, size) == 0)
            cache_complete(entry);
        else
            cache_fail(entry);
        cache_release(entry); // loader reference
    }
    cache_release(entry); // caller reference
}
