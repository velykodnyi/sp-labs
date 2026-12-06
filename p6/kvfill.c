#include "kv.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int keys, rounds, threads;
static char value[1025];

static void *fill(void *arg)
{
    long id = (long)arg;
    char key[32];
    for (int r = 0; r < rounds; r++)
        for (int i = id; i < keys; i += threads) {
            snprintf(key, sizeof key, "k%d", i);
            kv_put(key, value);
        }
    return NULL;
}

int main(int argc, char **argv)
{
    if (argc != 5) {
        fprintf(stderr, "usage: kvfill keys threads rounds file\n");
        return 2;
    }
    keys = atoi(argv[1]);
    threads = atoi(argv[2]);
    rounds = atoi(argv[3]);
    memset(value, 'x', 1024);
    kv_init(STRIPED);
    pthread_t t[64];
    for (long i = 0; i < threads; i++)
        pthread_create(&t[i], NULL, fill, (void *)i);
    for (int i = 0; i < threads; i++)
        pthread_join(t[i], NULL);
    if (kv_save(argv[4])) {
        perror(argv[4]);
        return 1;
    }
    printf("%d keys x 1 KiB x %d rounds saved to %s\n", keys, rounds, argv[4]);
    return 0;
}
