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
    pthread_exit("hello world");
}

int main()
{
    pthread_t tid;
    void* ret = NULL;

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

    char* p = ret;
    printf("main: returned from mythread: %s\n", p);
    printf("main: done\n");
    return 0;
}
