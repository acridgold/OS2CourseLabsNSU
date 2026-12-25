#include "proxy.h"

CacheEntry* cache = NULL;
pthread_mutex_t cache_lock = PTHREAD_MUTEX_INITIALIZER;

static void cache_wake_waiters(CacheEntry* entry)
{
    for (CacheWaiter* w = entry->waiters; w; w = w->next)
        sem_post(&w->sem);
}

CacheEntry* cache_get_or_create(const char* key, int* created)
{
    pthread_mutex_lock(&cache_lock);

    for (CacheEntry* cur_node = cache; cur_node; cur_node = cur_node->next)
    {
        if (strcmp(cur_node->key, key) == 0)
        {
            *created = 0;
            pthread_mutex_unlock(&cache_lock);
            return cur_node;
        }
    }

    CacheEntry* cur_node = calloc(1, sizeof(*cur_node));
    if (!cur_node)
    {
        pthread_mutex_unlock(&cache_lock);
        return NULL;
    }

    cur_node->key = strdup(key);
    if (!cur_node->key)
    {
        free(cur_node);
        pthread_mutex_unlock(&cache_lock);
        return NULL;
    }

    if (pthread_rwlock_init(&cur_node->rwlock, NULL) != 0)
    {
        free(cur_node->key);
        free(cur_node);
        pthread_mutex_unlock(&cache_lock);
        return NULL;
    }

    cur_node->next = cache;
    cache = cur_node;

    *created = 1;

    pthread_mutex_unlock(&cache_lock);
    return cur_node;
}

void cache_reserve(CacheEntry* entry, size_t capacity)
{
    pthread_rwlock_wrlock(&entry->rwlock);

    if (capacity > MAX_CACHE_SIZE)
    {
        entry->failed = 1;
        entry->done = 1;
        cache_wake_waiters(entry);
        pthread_rwlock_unlock(&entry->rwlock);
        return;
    }

    if (capacity > entry->capacity)
    {
        unsigned char* data = entry->data
                                  ? realloc(entry->data, capacity)
                                  : malloc(capacity);

        if (!data)
        {
            entry->failed = 1;
            entry->done = 1;
            cache_wake_waiters(entry);
            pthread_rwlock_unlock(&entry->rwlock);
            return;
        }

        entry->data = data;
        entry->capacity = capacity;
    }

    pthread_rwlock_unlock(&entry->rwlock);
}

void cache_append(CacheEntry* entry, const void* data, size_t size)
{
    pthread_rwlock_wrlock(&entry->rwlock);

    if (entry->done)
    {
        pthread_rwlock_unlock(&entry->rwlock);
        return;
    }

    if (size > MAX_CACHE_SIZE - entry->size)
    {
        entry->failed = 1;
        entry->done = 1;
        cache_wake_waiters(entry);
        pthread_rwlock_unlock(&entry->rwlock);
        return;
    }

    if (entry->size + size > entry->capacity)
    {
        size_t capacity = entry->capacity ? entry->capacity * 2 : 8192;

        while (capacity < entry->size + size)
            capacity *= 2;
        if (capacity > MAX_CACHE_SIZE)
            capacity = MAX_CACHE_SIZE;

        unsigned char* tmp = realloc(entry->data, capacity);

        if (!tmp)
        {
            entry->failed = 1;
            entry->done = 1;
            cache_wake_waiters(entry);
            pthread_rwlock_unlock(&entry->rwlock);
            return;
        }

        entry->data = tmp;
        entry->capacity = capacity;
    }

    memcpy(entry->data + entry->size, data, size);
    entry->size += size;

    cache_wake_waiters(entry);
    pthread_rwlock_unlock(&entry->rwlock);
}

void cache_finish(CacheEntry* entry, int failed)
{
    if (failed)
    {
        pthread_mutex_lock(&cache_lock);
        CacheEntry** link = &cache;
        while (*link && *link != entry)
            link = &(*link)->next;
        if (*link == entry)
            *link = entry->next;
        pthread_mutex_unlock(&cache_lock);
    }

    pthread_rwlock_wrlock(&entry->rwlock);
    entry->failed |= failed;
    entry->done = 1;
    cache_wake_waiters(entry);
    pthread_rwlock_unlock(&entry->rwlock);
}

int cache_copy_next(
    CacheEntry* entry,
    size_t* offset,
    unsigned char** copy,
    size_t* copy_size,
    int* done,
    int* failed)
{
    while (1)
    {
        CacheWaiter waiter;
        if (sem_init(&waiter.sem, 0, 0) != 0)
            return -1;

        pthread_rwlock_wrlock(&entry->rwlock);

        if (*offset < entry->size || entry->done)
        {
            size_t remaining = entry->size - *offset;

            *copy_size = remaining < CACHE_CHUNK_SIZE
                             ? remaining
                             : CACHE_CHUNK_SIZE;
            *copy = NULL;

            if (*copy_size > 0)
            {
                *copy = malloc(*copy_size);

                if (!*copy)
                {
                    pthread_rwlock_unlock(&entry->rwlock);
                    sem_destroy(&waiter.sem);
                    return -1;
                }

                memcpy(*copy, entry->data + *offset, *copy_size);
                *offset += *copy_size;
            }

            *done = entry->done && *offset >= entry->size;
            *failed = entry->failed;

            pthread_rwlock_unlock(&entry->rwlock);
            sem_destroy(&waiter.sem);
            return 0;
        }

        waiter.next = entry->waiters;
        entry->waiters = &waiter;

        pthread_rwlock_unlock(&entry->rwlock);

        while (sem_wait(&waiter.sem) == -1 && errno == EINTR)
        {
        }

        pthread_rwlock_wrlock(&entry->rwlock);

        CacheWaiter** link = &entry->waiters;
        while (*link != &waiter)
            link = &(*link)->next;

        *link = waiter.next;

        pthread_rwlock_unlock(&entry->rwlock);
        sem_destroy(&waiter.sem);
    }
}
