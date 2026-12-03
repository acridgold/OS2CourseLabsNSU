#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "queue.h"

int main(int argc, char** argv)
{
    int len = argc > 1 ? atoi(argv[1]) : 1000;
    srand(1);

    Storage* s = storage_init(len);
    printf("sync=%s len=%d\n", SYNC_NAME, len);
    start_threads(s);

    while (1)
    {
        sleep(1);
        printf("iters: '>'=%ld '<'=%ld '='=%ld | swaps: %ld %ld %ld\n",
               iters[0], iters[1], iters[2], swaps[0], swaps[1], swaps[2]);
    }
}
