#pragma once

#include <ucontext.h>

typedef struct {
    ucontext_t ctx;
    void *retval;
} uthread_t;

int uthread_create(uthread_t *thread, void *(*start_routine)(void *), void *arg);