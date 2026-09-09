#define _GNU_SOURCE
#include <stdio.h>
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
    return NULL;
}

int main()
{
    pthread_t tid;
    int err;

    mystruct_t s;
    s.num = 42;
    s.str = "pipka";

    err = pthread_create(&tid, NULL, mythread, &s);
    if (err) {
        printf("main: pthread_create() failed: %s\n", strerror(err));
        return -1;
    }

    err = pthread_join(tid, NULL);
    if (err) {
        printf("main: pthread_join() failed: %s\n", strerror(err));
        return -1;
    }

    return 0;
}