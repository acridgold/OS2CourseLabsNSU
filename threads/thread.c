#define _GNU_SOURCE
#include <stdio.h>
#include <pthread.h>
#include <string.h>
#include <errno.h>
#include <sys/types.h>
#include <unistd.h>

int global_var = 67;

typedef struct
{
    pthread_t returned_id;
} thread_arg_t;

void* mythread(void* arg)
{
    thread_arg_t* targ = arg;

    int local = 1;
    static int local_static = 2;
    const int local_const = 3;

    targ->returned_id = pthread_self();

    printf("mythread [%lu]: до изменения: local=%d  global_var=%d\n",
           (unsigned long)pthread_self(), local, global_var);

    printf("mythread: pid=%d ppid=%d gettid=%d\n", getpid(), getppid(), gettid());
    printf("mythread: pthread_self() = %lu\n", pthread_self());
    printf("mythread: local=%p local_static=%p local_const=%p global_var=%p\n\n",
           (void*)&local, (void*)&local_static,
           (void*)&local_const, (void*)&global_var);
    sleep(8);

    local = local + 100;
    global_var = global_var + 100;

    printf("mythread [%lu]: после изменения: local=%d  global_var=%d\n\n",
           (unsigned long)pthread_self(), local, global_var);

    sleep(8);

    return NULL;
}

int main()
{
    pthread_t tid1, tid2;
    thread_arg_t arg1, arg2;

    int local = 300;
    static int local_static = 400;
    const int local_const = 500;

    printf("watch -d -n 1 cat /proc/%d/maps\n", getpid());
    sleep(10);
    printf("main: pid=%d ppid=%d gettid=%d\n", getpid(), getppid(), gettid());
    printf("main: pthread_self() = %lu\n", pthread_self());
    printf("main: local=%p local_static=%p local_const=%p global_var=%p\n\n", \
        (void*)&local, (void*)&local_static, \
        (void*)&local_const, (void*)&global_var);

    int err = pthread_create(&tid1, NULL, mythread, &arg1);
    int err1 = pthread_create(&tid2, NULL, mythread, &arg2);

    if (err)
    {
        printf("main: pthread_create() failed: %s\n", strerror(err));
        return -1;
    }

    if (err1)
    {
        printf("main: pthread_create() failed: %s\n", strerror(err1));
        return -1;
    }
    sleep(5);
    pthread_join(tid1, NULL);
    pthread_join(tid2, NULL);

    sleep(10);
    printf("main: local=%d\n", local);
    printf("main: global_var=%d\n\n", global_var);

    return 0;
}
