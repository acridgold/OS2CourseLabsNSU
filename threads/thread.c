#define _GNU_SOURCE
#include <stdio.h>
#include <pthread.h>
#include <string.h>
#include <errno.h>
#include <sys/types.h>
#include <unistd.h>

void* mythread(void* arg)
{
    printf("mythread: tid = %d\n", gettid());
    return NULL;
}

int main()
{
    pthread_attr_t attr;
    int err;

    err = pthread_attr_init(&attr);
    if (err) {
        printf("main: pthread_attr_init() failed: %s\n", strerror(err));
        return -1;
    }

    err = pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (err) {
        printf("main: pthread_attr_setdetachstate() failed: %s\n", strerror(err));
        pthread_attr_destroy(&attr);
        return -1;
    }

    while (true)
    {
        pthread_t tid;
        err = pthread_create(&tid, &attr, mythread, NULL);
        if (err)
        {
            printf("main: pthread_create() failed: %s\n", strerror(err));
            pthread_attr_destroy(&attr);
            return -1;
        }
    }

    pthread_attr_destroy(&attr);
    return 0;
}