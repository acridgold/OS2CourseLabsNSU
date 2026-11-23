#pragma once

#include <ucontext.h>

typedef struct uthread {
    ucontext_t ctx;
    void *stack;
    void *(*start_routine)(void *);
    void *arg;
    void *retval;
    int finished;
    struct uthread *next;
} uthread_t;

int uthread_create(uthread_t *thread, void *(*start_routine)(void *), void *arg);
int uthread_start(void);