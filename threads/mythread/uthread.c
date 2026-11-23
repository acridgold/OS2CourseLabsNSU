#define _GNU_SOURCE
#include "uthread.h"
#include <stdlib.h>
#include <signal.h>
#include <sys/time.h>
#include <unistd.h>

#define STACK_SIZE (256 * 1024)
#define SEC 1

static uthread_t* head = NULL;
static uthread_t* current = NULL;

static ucontext_t main_ctx;
static volatile sig_atomic_t started = 0;

static void execute(void)
{
    current->retval = current->start_routine(current->arg);
    current->finished = 1;

    while (1)
        pause();
}

static uthread_t* pick_next(void)
{
    uthread_t* next = current->next;

    while (next != current && next->finished)
        next = next->next;

    if (next == current && current->finished)
        return NULL;

    return next;
}

static void timer_handler(int signum)
{
    (void)signum;

    if (!current)
        return;

    uthread_t* next = pick_next();

    if (!next)
    {
        struct itimerval timer = {0};
        setitimer(ITIMER_REAL, &timer, NULL);

        current = NULL;
        setcontext(&main_ctx);
        return;
    }

    if (next == current)
        return;

    uthread_t* prev = current;
    current = next;

    swapcontext(&prev->ctx, &current->ctx);
}

int uthread_create(uthread_t* thread,
                   void* (*start_routine)(void*),
                   void* arg)
{
    if (!thread || !start_routine)
        return -1;

    thread->stack = malloc(STACK_SIZE);

    if (!thread->stack)
        return -1;

    thread->start_routine = start_routine;
    thread->arg = arg;
    thread->retval = NULL;
    thread->finished = 0;
    thread->next = NULL;

    if (getcontext(&thread->ctx) == -1)
    {
        free(thread->stack);
        return -1;
    }

    thread->ctx.uc_stack.ss_sp = thread->stack;
    thread->ctx.uc_stack.ss_size = STACK_SIZE;
    thread->ctx.uc_stack.ss_flags = 0;
    thread->ctx.uc_link = NULL;

    makecontext(&thread->ctx, execute, 0);

    if (!head)
    {
        head = thread;
        thread->next = thread;
    }
    else
    {
        uthread_t* tail = head;

        while (tail->next != head)
            tail = tail->next;

        tail->next = thread;
        thread->next = head;
    }

    return 0;
}

int uthread_start(void)
{
    if (!head || started)
        return -1;

    struct sigaction sa = {0};

    sa.sa_handler = timer_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;

    if (sigaction(SIGALRM, &sa, NULL) == -1)
        return -1;

    current = head;

    started = 1;

    if (getcontext(&main_ctx) == -1)
    {
        started = 0;
        return -1;
    }

    if (started)
    {
        struct itimerval timer = {0};

        timer.it_value.tv_sec = SEC;
        timer.it_interval.tv_sec = SEC;

        if (setitimer(ITIMER_REAL, &timer, NULL) == -1)
        {
            started = 0;
            current = NULL;
            return -1;
        }

        setcontext(&current->ctx);
    }

    started = 0;
    return 0;
}