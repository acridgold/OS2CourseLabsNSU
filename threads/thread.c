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
    pthread_detach(pthread_self());
    return NULL;
}

int main()
{
    while (true)
    {
        pthread_t tid;
        int err = pthread_create(&tid, NULL, mythread, NULL);
        if (err)
        {
            printf("main: pthread_create() failed: %s\n", strerror(err));
            return -1;
        }
    }
    return 0;
}
