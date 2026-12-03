#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <string.h>
#include <errno.h>
#include <sys/types.h>
#include <unistd.h>

#include <sched.h>
#include <time.h>
#include <sys/resource.h>

#include "queue.h"

#define RED "\033[41m"
#define NOCOLOR "\033[0m"

// Параметры запуска
static int queue_size = 1000000;
static int reader_cpu = 1;
static int writer_cpu = 1;
static int use_yield = 1;
static int delay_every = 0;
static int total = 0;

static long order_errors = 0;

void set_cpu(int n)
{
    int err;
    cpu_set_t cpuset;
    pthread_t tid = pthread_self();

    if (n < 0)
    {
        printf("set_cpu: no pinning\n");
        return;
    }

    CPU_ZERO(&cpuset);
    CPU_SET(n, &cpuset);

    err = pthread_setaffinity_np(tid, sizeof(cpu_set_t), &cpuset);
    if (err)
    {
        printf("set_cpu: pthread_setaffinity failed for cpu %d\n", n);
        return;
    }

    printf("set_cpu: set cpu %d\n", n);
}

void* reader(void* arg)
{
    int expected = 0;
    int got = 0;
    queue_t* q = (queue_t*)arg;

    printf("reader [%d %d %d]\n", getpid(), getppid(), gettid());

    set_cpu(reader_cpu);

    while (total == 0 || got < total)
    {
        int val = -1;
        int ok = queue_get(q, &val);

        if (!ok)
            continue;

        if (expected != val)
        {
            order_errors++;

            if (order_errors <= 10)
                printf(RED "ERROR: get value is %d but expected - %d"
                       NOCOLOR "\n", val, expected);
        }

        expected = val + 1;
        got++;
    }

    return NULL;
}

void* writer(void* arg)
{
    int i = 0;
    queue_t* q = (queue_t*)arg;

    printf("writer [%d %d %d]\n", getpid(), getppid(), gettid());

    set_cpu(writer_cpu);

    while (total == 0 || i < total)
    {
        int ok = queue_add(q, i);

        if (!ok)
            continue;

        i++;

        if (delay_every > 0 && i % delay_every == 0)
        {
            // usleep(1);
        }
    }

    return NULL;
}

static double elapsed(const struct timespec* a,
                      const struct timespec* b)
{
    return (double)(b->tv_sec - a->tv_sec) +
        (double)(b->tv_nsec - a->tv_nsec) / 1e9;
}

static double tv_to_sec(const struct timeval* tv)
{
    return (double)tv->tv_sec +
        (double)tv->tv_usec / 1e6;
}

static void usage(const char* prog)
{
    fprintf(stderr,
            "Usage: %s [-q queue_size] [-r reader_cpu] [-w writer_cpu]\n"
            "          [-y 0|1] [-d N] [-n total]\n"
            "  -r/-w -1  do not pin thread to CPU\n"
            "  -y 0      disable sched_yield()\n"
            "  -d N      usleep(1) after every N writes\n"
            "  -n 0      infinite mode (original behavior)\n",
            prog);
}

int main(int argc, char** argv)
{
    pthread_t tid_r, tid_w;
    queue_t* q;
    int err;
    int opt;

    while ((opt = getopt(argc, argv, "q:r:w:y:d:n:h")) != -1)
    {
        switch (opt)
        {
        case 'q': queue_size = atoi(optarg);
            break;
        case 'r': reader_cpu = atoi(optarg);
            break;
        case 'w': writer_cpu = atoi(optarg);
            break;
        case 'y': use_yield = atoi(optarg);
            break;
        case 'd': delay_every = atoi(optarg);
            break;
        case 'n': total = atoi(optarg);
            break;
        default:
            usage(argv[0]);
            return 1;
        }
    }

    if (queue_size <= 0 || total < 0 || delay_every < 0 ||
        (use_yield != 0 && use_yield != 1))
    {
        usage(argv[0]);
        return 1;
    }

    printf("main [%d %d %d]\n", getpid(), getppid(), gettid());

    printf("params: queue_size=%d reader_cpu=%d writer_cpu=%d "
           "yield=%d delay_every=%d total=%d\n",
           queue_size, reader_cpu, writer_cpu,
           use_yield, delay_every, total);

    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);

    q = queue_init(queue_size);

    if (!q)
    {
        fprintf(stderr, "main: queue_init() failed\n");
        return 1;
    }

    err = pthread_create(&tid_r, NULL, reader, q);
    if (err)
    {
        printf("main: pthread_create() failed: %s\n", strerror(err));
        return -1;
    }

    if (use_yield)
        sched_yield();

    err = pthread_create(&tid_w, NULL, writer, q);
    if (err)
    {
        printf("main: pthread_create() failed: %s\n", strerror(err));
        return -1;
    }

    // Бесконечный режим — исходное поведение
    if (total == 0)
    {
        pthread_exit(NULL);
        return 0;
    }

    // Конечный режим — ждём завершения потоков
    pthread_join(tid_r, NULL);
    pthread_join(tid_w, NULL);

    clock_gettime(CLOCK_MONOTONIC, &t1);

    // Статистика после завершения потоков
    int final_size = q->count;
    long add_attempts = q->add_attempts;
    long get_attempts = q->get_attempts;
    long add_count = q->add_count;
    long get_count = q->get_count;

    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);

    int ok = (order_errors == 0 &&
        add_count == total &&
        get_count == total &&
        final_size == 0);

    printf("RESULT queue_max=%d reader_cpu=%d writer_cpu=%d "
           "yield=%d delay_every=%d total=%d "
           "wall=%.3f user=%.3f sys=%.3f "
           "add_attempts=%ld get_attempts=%ld "
           "add_count=%ld get_count=%ld "
           "errors=%ld ok=%d\n",
           queue_size, reader_cpu, writer_cpu,
           use_yield, delay_every, total,
           elapsed(&t0, &t1),
           tv_to_sec(&ru.ru_utime),
           tv_to_sec(&ru.ru_stime),
           add_attempts, get_attempts,
           add_count, get_count,
           order_errors, ok);

    fflush(stdout);

    return 0;
}
