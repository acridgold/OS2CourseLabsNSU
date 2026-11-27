#pragma once

typedef struct mythread *mythread_t;

int mythread_create(mythread_t *thread, void *(*start_routine)(void *), void *arg);
int mythread_join(mythread_t thread, void **retval);
int mythread_detach(mythread_t thread);