#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>

void sigint_handler(int sig)
{
    const char msg[] = "sigint_handler: got SIGINT\n";
    write(STDOUT_FILENO, msg, sizeof(msg) - 1); //async-signal-safe, читай `man 7 signal-safety`
}

// Поток 1: не реагирует
void* thread1(void* arg)
{
    sigset_t set;
    int err;

    sigfillset(&set);
    err = pthread_sigmask(SIG_BLOCK, &set, NULL);
    if (err)
    {
        printf("thread1: pthread_sigmask() failed: %s\n", strerror(err));
        return NULL;
    }

    printf("thread1: tid = %d, all signals blocked\n", gettid());
    while (1)
    {
        sleep(1);
    }
    return NULL;
}

// Поток 2: SIGINT
void* thread2(void* arg)
{
    sigset_t set;
    int err;

    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    err = pthread_sigmask(SIG_UNBLOCK, &set, NULL);
    if (err)
    {
        printf("thread2: pthread_sigmask() failed: %s\n", strerror(err));
        return NULL;
    }

    printf("thread2: tid = %d, waiting for SIGINT handler\n", gettid());
    while (1)
    {
        pause();
    }
    return NULL;
}

// Поток 3: SIGTERM
void* thread3(void* arg)
{
    sigset_t set;
    int sig, err;

    sigemptyset(&set);
    sigaddset(&set, SIGTERM);

    printf("thread3: tid = %d, waiting for SIGTERM in sigwait()\n", gettid());
    while (1)
    {
        err = sigwait(&set, &sig);
        if (err)
        {
            printf("thread3: sigwait() failed: %s\n", strerror(err));
            return NULL;
        }
        printf("thread3: got signal %d (%s) via sigwait()\n", sig, strsignal(sig));
    }
    return NULL;
}

int main()
{
    pthread_t t1, t2, t3;
    sigset_t set;
    struct sigaction sa;
    int err;

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = sigint_handler;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGINT, &sa, NULL) == -1)
    {
        perror("main: sigaction");
        return -1;
    }

    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    sigaddset(&set, SIGTERM);
    err = pthread_sigmask(SIG_BLOCK, &set, NULL);
    if (err)
    {
        printf("main: pthread_sigmask() failed: %s\n", strerror(err));
        return -1;
    }

    if ((err = pthread_create(&t1, NULL, thread1, NULL)) ||
        (err = pthread_create(&t2, NULL, thread2, NULL)) ||
        (err = pthread_create(&t3, NULL, thread3, NULL)))
    {
        printf("main: pthread_create() failed: %s\n", strerror(err));
        return -1;
    }

    printf("main: pid = %d, send signals with kill -INT %d / kill -TERM %d\n",
           getpid(), getpid(), getpid());

    pthread_join(t1, NULL);
    pthread_join(t2, NULL);
    pthread_join(t3, NULL);
    return 0;
}