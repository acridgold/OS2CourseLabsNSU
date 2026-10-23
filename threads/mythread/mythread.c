#define _GNU_SOURCE
#include "mythread.h"
#include <errno.h>
#include <sched.h>
#include <stdint.h>
#include <sys/mman.h>

#define STACK_SIZE (1024 * 1024)

struct mythread {
    volatile int tid;
    void *(*fn)(void *);
    void *arg;
    void *retval;
};

static int entry(void *p)
{
    struct mythread *t = p;
    t->retval = t->fn(t->arg);
    return 0;
}

int mythread_create(mythread_t *thread, void *(*start_routine)(void *), void *arg)
{
    if (!thread || !start_routine)
        return EINVAL;

    char *stack = mmap(NULL, STACK_SIZE, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
    if (stack == MAP_FAILED)
        return ENOMEM;

    struct mythread *t =
        (struct mythread *)(((uintptr_t)stack + STACK_SIZE - sizeof *t) & ~(uintptr_t)15);
    t->tid = 0;
    t->fn = start_routine;
    t->arg = arg;
    t->retval = NULL;

    int flags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD |
                CLONE_SYSVSEM | CLONE_PARENT_SETTID | CLONE_CHILD_CLEARTID;

    if (clone(entry, t, flags, t, &t->tid, NULL, &t->tid) == -1) {
        munmap(stack, STACK_SIZE);
        return EAGAIN;
    }

    *thread = t;
    return 0;
}