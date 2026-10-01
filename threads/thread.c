#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <string.h>
#include <errno.h>
#include <sys/types.h>
#include <unistd.h>

typedef struct {
    int   num;
    char* str;
} mystruct_t;

void* mythread(void* arg)
{
    mystruct_t* s = arg;
    printf("mythread: tid = %d\n", gettid());
    printf("mythread: struct { \n\t\t\t\tnum = %d, \n\t\t\t\tstr = \"%s\" \n\t\t\t\t}\n", s->num, s->str);
    free(s);
    return NULL;
}

int main()
{
    pthread_attr_t attr;
    pthread_t tid;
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

    mystruct_t* s = malloc(sizeof(*s));
    if (!s) {
        printf("main: malloc() failed\n");
        pthread_attr_destroy(&attr);
        return -1;
    }
    s->num = 42;
    s->str = "pipka";

    err = pthread_create(&tid, &attr, mythread, s);
    if (err) {
        printf("main: pthread_create() failed: %s\n", strerror(err));
        free(s);
        pthread_attr_destroy(&attr);
        return -1;
    }

    pthread_attr_destroy(&attr);

    sleep(1);
    return 0;
}