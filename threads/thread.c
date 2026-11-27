#include "mythread/uthread.h"
#include <stdio.h>
#include <unistd.h>

static void* worker_b(void* arg)
{
    (void)arg;

    while (1)
        write(STDOUT_FILENO, "B", 1);

    return NULL;
}

static void* worker_a(void* arg)
{
    (void)arg;
    uthread_t t;
    uthread_create(&t, worker_b, NULL);

    while (1)
        write(STDOUT_FILENO, "A", 1);

    return NULL;
}

static void* worker_c(void* arg)
{
    printf("\nПоток C получил: %s\n", (char*)arg);
    return "C завершился";
}

int main(void)
{
    uthread_t t1, t2, t3;

    if (uthread_create(&t1, worker_a, NULL) != 0 ||
        uthread_create(&t2, worker_b, NULL) != 0 ||
        uthread_create(&t3, worker_c, "Hi Bro!") != 0)
    {
        printf("Ошибка создания потоков\n");
        return 1;
    }

    printf("Запускаем пользовательские потоки...\n");
    fflush(stdout);

    if (uthread_start() != 0)
    {
        printf("Ошибка запуска планировщика\n");
        return 1;
    }

    printf("Лол...\n");
    printf("Это...\n");
    printf("Работает...\n");

    return 0;
}
