#pragma once

int cas(int *addr, int expected, int desired);

// state: 0 - free, 1 - locked
typedef struct { int state; } my_spinlock_t;

void my_spinlock_init(my_spinlock_t *s);
void my_spinlock_destroy(my_spinlock_t *s);
void my_spinlock_lock(my_spinlock_t *s);
void my_spinlock_unlock(my_spinlock_t *s);

// state: 0 - free, 1 - locked
typedef struct { int state; } my_mutex_t;

void my_mutex_init(my_mutex_t *m);
void my_mutex_destroy(my_mutex_t *m);
void my_mutex_lock(my_mutex_t *m);
void my_mutex_unlock(my_mutex_t *m);

