#ifndef QUEUE_H
#define QUEUE_H

#include <pthread.h>

// -DSYNC_SPIN / -DSYNC_RW / (по умолчанию мутекс)
#if defined(SYNC_SPIN)
#define SYNC_NAME "Спинлок"
#define sync_t    pthread_spinlock_t
#define SYNC_INIT(l) pthread_spin_init(l, 0)
#define LOCK_R    pthread_spin_lock
#define LOCK_W    pthread_spin_lock
#define UNLOCK    pthread_spin_unlock
#elif defined(SYNC_RW)
#define SYNC_NAME "RW-блок"
#define sync_t    pthread_rwlock_t
#define SYNC_INIT(l) pthread_rwlock_init(l, NULL)
#define LOCK_R    pthread_rwlock_rdlock
#define LOCK_W    pthread_rwlock_wrlock
#define UNLOCK    pthread_rwlock_unlock
#else
#define SYNC_NAME "Мьютекс"
#define sync_t    pthread_mutex_t
#define SYNC_INIT(l) pthread_mutex_init(l, NULL)
#define LOCK_R    pthread_mutex_lock
#define LOCK_W    pthread_mutex_lock
#define UNLOCK    pthread_mutex_unlock
#endif

typedef struct _Node
{
    char value[100];
    struct _Node* next;
    sync_t sync;
} Node;

typedef struct _Storage
{
    Node* first; // вечная голова
} Storage;

extern long iters[3];
extern long swaps[3];

Storage* storage_init(int len);
void start_threads(Storage* s);
int storage_check(Storage* s);

#endif
