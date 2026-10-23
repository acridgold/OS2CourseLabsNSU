#include "mythread/mythread.h"
#include <stdio.h>
#include <unistd.h>

static volatile int done;

static void* hello(void* arg)
{
    done = (int)(long)arg;
    return NULL;
}

int main(void)
{
    mythread_t t;

    int r = mythread_create(&t, hello, (void*)42);
    printf("mythread_create вернул %d\n", r);

    sleep(1);
    printf("поток записал: %d (ожидаем 42)\n", done);

    printf("create(NULL, ...) = %d\n", mythread_create(NULL, hello, NULL));
    return 0;
}
