#define _GNU_SOURCE
#include "uthread.h"
#include <stdlib.h>

#define STACK_SIZE (256 * 1024)

static uthread_t *cur_thread;
static void *(*cur_fn)(void *);
static void *cur_arg;

static void execute(void) {
    cur_thread->retval = cur_fn(cur_arg);
}

int uthread_create(uthread_t *thread, void *(*start_routine)(void *), void *arg) {
    if (!thread || !start_routine)
        return -1;

    void *stack = malloc(STACK_SIZE);
    if (!stack)
        return -1;

    ucontext_t caller;
    if (getcontext(&thread->ctx) == -1) { // Собираем состояние main
        free(stack);
        return -1;
    }
    thread->ctx.uc_stack.ss_sp = stack;
    thread->ctx.uc_stack.ss_size = STACK_SIZE;
    thread->ctx.uc_link = &caller;
    thread->retval = NULL;
    makecontext(&thread->ctx, execute, 0); // Меняем структуру так, чтобы сразу исполнялась execute с аргументами

    cur_thread = thread;
    cur_fn = start_routine;
    cur_arg = arg;

    if (swapcontext(&caller, &thread->ctx) == -1) { // Сохраняем контекст в caller и переключаемся на ctx, aka. Запуск
        free(stack);
        return -1;
    }

    free(stack);
    return 0;
}