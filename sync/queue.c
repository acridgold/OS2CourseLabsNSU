#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

#include "queue.h"

long iters[3];
long swaps[3];

static Node* node_new(const char* str)
{
    Node* n = malloc(sizeof(Node));
    if (!n)
    {
        printf("malloc failed\n");
        abort();
    }
    strcpy(n->value, str);
    n->next = NULL;
    if (SYNC_INIT(&n->sync) != 0)
    {
        printf("sync init failed\n");
        abort();
    }
    return n;
}

Storage* storage_init(int len)
{
    Storage* s = malloc(sizeof(Storage));
    s->first = node_new("");
    Node* last = s->first;

    for (int i = 0; i < len; i++)
    {
        char buf[100];
        int l = 1 + rand() % 99;
        memset(buf, 'a', l);
        buf[l] = '\0';
        last->next = node_new(buf);
        last = last->next;
    }
    return s;
}

static long count_pairs(Storage* s, int mode)
{
    long cnt = 0;

    Node* cur = s->first;
    LOCK_R(&cur->sync);
    Node* nxt = cur->next;
    if (!nxt)
    {
        UNLOCK(&cur->sync);
        return 0;
    }
    LOCK_R(&nxt->sync);
    UNLOCK(&cur->sync);
    cur = nxt;

    while (1)
    {
        nxt = cur->next;
        if (!nxt)
            break;
        LOCK_R(&nxt->sync);

        size_t a = strlen(cur->value);
        size_t b = strlen(nxt->value);

        switch (mode)
        {
        case 0:
            if (a < b)
                cnt++;
            break;

        case 1:
            if (a > b)
                cnt++;
            break;

        case 2:
            if (a == b)
                cnt++;
            break;

        default:
            fprintf(stderr, "Error: invalid count_pairs mode %d\n", mode);
            abort();
        }

        UNLOCK(&cur->sync);
        cur = nxt;
    }
    UNLOCK(&cur->sync);
    return cnt;
}

static void swap_pass(Storage* s, unsigned int* seed, long* counter)
{
    Node* prev = s->first;
    LOCK_W(&prev->sync);
    Node* a = prev->next;
    if (!a)
    {
        UNLOCK(&prev->sync);
        return;
    }
    LOCK_W(&a->sync);

    while (1)
    {
        Node* b = a->next;
        if (!b)
            break;
        LOCK_W(&b->sync);

        if (rand_r(seed) % 2)
        {
            prev->next = b;
            a->next = b->next;
            b->next = a;
            (*counter)++;

            UNLOCK(&prev->sync);
            prev = b; // следующая нода должна быть А
        }
        else
        {
            UNLOCK(&prev->sync);
            prev = a;
            a = b;
        }
    }
    UNLOCK(&prev->sync);
    UNLOCK(&a->sync);
}

typedef struct
{
    Storage* s;
    int id;
} targ_t;

static void* scanner(void* arg)
{
    targ_t* t = arg;
    while (1)
    {
        count_pairs(t->s, t->id);
        iters[t->id]++;
    }
    return NULL;
}

static void* swapper(void* arg)
{
    targ_t* t = arg;
    unsigned int seed = 12345 + t->id;
    while (1)
        swap_pass(t->s, &seed, &swaps[t->id]);
    return NULL;
}

void start_threads(Storage* s)
{
    pthread_t tid;
    for (int i = 0; i < 3; i++)
    {
        targ_t* a = malloc(sizeof(targ_t));
        a->s = s;
        a->id = i;
        pthread_create(&tid, NULL, scanner, a);

        targ_t* b = malloc(sizeof(targ_t));
        b->s = s;
        b->id = i;
        pthread_create(&tid, NULL, swapper, b);
    }
}

int storage_check(Storage* s)
{
    int cnt = 0;
    Node* cur = s->first;
    LOCK_R(&cur->sync);
    while (cur->next)
    {
        Node* nxt = cur->next;
        LOCK_R(&nxt->sync);
        UNLOCK(&cur->sync);
        cur = nxt;
        cnt++;
    }
    UNLOCK(&cur->sync);
    return cnt;
}
