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
    void* ret = NULL;

    while (true)
    {
        pthread_t tid;

        int err = pthread_create(&tid, NULL, mythread, NULL);
        if (err)
        {
            printf("main: pthread_create() failed: %s\n", strerror(err));
            return -1;
        }

        if (pthread_join(tid, &ret))
        {
            printf("main: pthread_join() failed: %s\n", strerror(err));
        }
    }
    return 0;
}
