#include "mythread/uthread.h"
#include <stdio.h>
#include <unistd.h>

static void* worker(void* arg)
{
    printf("поток получил: %s\n", (char*)arg);
    return arg;
}

int main(void)
{
    // gcc -Wall -Wextra -I uthread main.c mythread/uthread.c -o demo
    uthread_t t;
    if (uthread_create(&t, worker, "привет") == 0)
        printf("успех, результат: %s\n", (char*)t.retval);
    else
        printf("неуспех\n");
    return 0;
}
