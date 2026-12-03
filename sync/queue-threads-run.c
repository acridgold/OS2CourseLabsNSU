#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <sys/resource.h>

#include "queue.h"

static double tv_to_sec(const struct timeval* tv)
{
    return (double)tv->tv_sec + (double)tv->tv_usec / 1e6;
}

int main(int argc, char** argv)
{
    int len = argc > 1 ? atoi(argv[1]) : 1000;
    int secs = argc > 2 ? atoi(argv[2]) : 10;
    srand(1);

    Storage* s = storage_init(len);

    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    start_threads(s);

    sleep(secs);

    clock_gettime(CLOCK_MONOTONIC, &t1);
    double elapsed = (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9;

    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    double user = tv_to_sec(&ru.ru_utime);
    double sys = tv_to_sec(&ru.ru_stime);

    // проверка целостности: список не потерял и не размножил записи
    int ok = (storage_check(s) == len);

    printf("%s;%d;%.3f;%.3f;%.3f;%.0f;%ld;%ld;%ld;%ld;%ld;%ld;%s\n",
           SYNC_NAME, len, user, sys, elapsed, (user + sys) / elapsed * 100.0,
           iters[0], iters[1], iters[2], swaps[0], swaps[1], swaps[2], ok ? "да" : "нет");
    fflush(stdout);
    exit(0);
}
