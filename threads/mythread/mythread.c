#define _GNU_SOURCE
#include "mythread.h"
#include <errno.h>
#include <linux/futex.h>
#include <sched.h>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#define STACK_SIZE (1024 * 1024)

struct mythread
{
    int tid;
    int isDetached;
    void*(*fn)(void*);
    void* arg;
    void* retval;
    void* stack;
    struct mythread* next;
};

static struct mythread* detached;

static void reap(void)
{
    struct mythread** pp = &detached;
    while (*pp)
    {
        struct mythread* t = *pp;
        if (t->tid == 0)
        {
            *pp = t->next;
            munmap(t->stack, STACK_SIZE);
        }
        else
        {
            pp = &t->next;
        }
    }
}

static int cleaner_started = 0;

static int cleaner(void* arg)
{
    (void)arg;

    while (1)
    {
        reap();
        usleep(10000);
    }
    return 0;
}

static int start_cleaner(void)
{
    char* stack = mmap(NULL, STACK_SIZE, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);

    if (stack == MAP_FAILED)
        return -1;

    void* stack_top = (void*)(((uintptr_t)stack + STACK_SIZE) & ~(uintptr_t)15);
    
    int flags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND |
                CLONE_THREAD | CLONE_SYSVSEM;

    if (clone(cleaner, stack_top, flags, NULL) == -1)
    {
        munmap(stack, STACK_SIZE);
        return -1;
    }

    return 0;
}

static int entry(void* p)
{
    struct mythread* t = p;
    t->retval = t->fn(t->arg);
    return 0;
}

int mythread_create(mythread_t* thread, void*(*start_routine)(void*), void* arg)
{
    if (!thread || !start_routine)
        return EINVAL;

    if (!cleaner_started)
    {
        if (start_cleaner() == 0)
            cleaner_started = 1;
    }

    reap();

    char* stack = mmap(NULL, STACK_SIZE, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
    if (stack == MAP_FAILED)
        return ENOMEM;

    struct mythread* t =
        (struct mythread*)(((uintptr_t)stack + STACK_SIZE - sizeof *t) & ~(uintptr_t)15);
    t->tid = 0;
    t->isDetached = 0;
    t->fn = start_routine;
    t->arg = arg;
    t->retval = NULL;
    t->stack = stack;
    t->next = NULL;

    int flags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD |
        CLONE_SYSVSEM | CLONE_PARENT_SETTID | CLONE_CHILD_CLEARTID;
    // как поточек отработает, ядро из-за CLONE_CHILD_CLEARTID очистит вызовет futex_wake(проснется join()) и очистит tid

    if (clone(entry, t, flags, t, (int*)&t->tid, NULL, (int*)&t->tid) == -1)
    {
        munmap(stack, STACK_SIZE);
        return EAGAIN;
    }

    *thread = t;
    return 0;
}

int mythread_join(mythread_t t, void** retval)
{
    if (t->isDetached)
        return EINVAL;

    if (t->tid == syscall(SYS_gettid))
        return EDEADLK; // self join

    int tid;
    while ((tid = t->tid) != 0)
        syscall(SYS_futex, &t->tid, FUTEX_WAIT, tid, NULL, NULL, 0);

    if (retval)
        *retval = t->retval;
    munmap(t->stack, STACK_SIZE);
    return 0;
}

int mythread_detach(mythread_t t)
{
    if (t->isDetached)
        return EINVAL;

    t->isDetached = 1;
    t->next = detached;
    detached = t;
    reap();
    return 0;
}