#pragma once

typedef struct mythread *mythread_t;

#define MYTHREAD_CANCELED ((void *)-1)

int mythread_create(mythread_t *thread, void *(*start_routine)(void *), void *arg);
