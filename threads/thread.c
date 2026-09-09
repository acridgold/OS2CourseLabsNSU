#define _GNU_SOURCE
#include <stdio.h>
#include <pthread.h>
#include <string.h>
#include <errno.h>
#include <sys/types.h>
#include <unistd.h>

void* mythread(void* arg)
{
    sleep(1);
    printf("mythread: done\n");
    return NULL;
}

int main()
{
    pthread_t tid;

    int err = pthread_create(&tid, NULL, mythread, NULL);

    if (err)
    {
        printf("main: pthread_create() failed: %s\n", strerror(err));
        return -1;
    }

    if (pthread_join(tid, NULL))
    {
        printf("main: pthread_join() failed: %s\n", strerror(err));
    }
    printf("main: done\n");
    return 0;
}
