#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <string.h>
#include <unistd.h>

void cleanup_handler(void* arg)
{
    printf("cleanup: freeing memory at %p\n", arg);
    free(arg);
}

void* mythread(void* arg)
{
    char* str = malloc(strlen("hello world") + 1);
    if (!str) {
        printf("mythread: malloc() failed\n");
        return NULL;
    }
    strcpy(str, "hello world");

    pthread_cleanup_push(cleanup_handler, str);

    while (1) {
        printf("mythread: %s\n", str);
        sleep(1);
    }

    pthread_cleanup_pop(1);

    return NULL;
}

int main()
{
    pthread_t tid;
    int err;

    err = pthread_create(&tid, NULL, mythread, NULL);
    if (err) {
        printf("main: pthread_create() failed: %s\n", strerror(err));
        return -1;
    }

    sleep(3);

    err = pthread_cancel(tid);
    if (err) {
        printf("main: pthread_cancel() failed: %s\n", strerror(err));
        return -1;
    }

    err = pthread_join(tid, NULL);
    if (err) {
        printf("main: pthread_join() failed: %s\n", strerror(err));
        return -1;
    }

    printf("main: thread cancelled\n");
    return 0;
}