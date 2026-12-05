#include "kv.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int mode, iters = 20000, keys = 10000, seconds = 2;
static volatile int stop;

static void *test(void *arg)
{
    long id = (long)arg;
    char key[32], val[32], buf[64];
    for (int i = 0; i < iters; i++) {
        kv_add("counter", 1);
        snprintf(key, sizeof key, "t%ldk%d", id, i % 100);
        snprintf(val, sizeof val, "v%d", i);
        kv_put(key, val);
        if (kv_get(key, buf, sizeof buf) || strcmp(buf, val))
            printf("thread %ld: wrong value for %s\n", id, key);
        if (kv_put("bad key", "x") == 0 || kv_put("", "x") == 0 ||
            kv_get("../etc", buf, sizeof buf) == 0)
            printf("bad input accepted\n");
    }
    return NULL;
}

static void *bench(void *arg)
{
    unsigned seed = (unsigned)(long)arg;
    long ops = 0;
    char key[32], buf[64];
    while (!stop) {
        snprintf(key, sizeof key, "k%d", rand_r(&seed) % keys);
        if (rand_r(&seed) % 10 == 0)
            kv_put(key, "new value");
        else
            kv_get(key, buf, sizeof buf);
        ops++;
    }
    return (void *)ops;
}

int main(int argc, char **argv)
{
    const char *names[] = {"none", "global", "striped"};
    while (mode < 2 && argc > 1 && strcmp(argv[1], names[mode]))
        mode++;
    int threads = argc > 2 ? atoi(argv[2]) : 8;
    int is_bench = argc > 3 && !strcmp(argv[3], "bench");
    if (argc > 3 && !is_bench)
        iters = atoi(argv[3]);
    kv_init(mode);
    pthread_t t[64];
    if (!is_bench) {
        for (long i = 0; i < threads; i++)
            pthread_create(&t[i], NULL, test, (void *)i);
        char buf[32] = "0";
        for (int i = 0; i < threads; i++)
            pthread_join(t[i], NULL);
        kv_get("counter", buf, sizeof buf);
        long counter = atol(buf);
        printf("%s, %d threads: counter=%ld, expected %ld\n", names[mode], threads, counter,
               (long)threads * iters);
        return counter != (long)threads * iters;
    }
    char key[32];
    for (int i = 0; i < keys; i++) {
        snprintf(key, sizeof key, "k%d", i);
        kv_put(key, "value");
    }
    for (long i = 0; i < threads; i++)
        pthread_create(&t[i], NULL, bench, (void *)(i + 1));
    sleep(seconds);
    stop = 1;
    long total = 0;
    for (int i = 0; i < threads; i++) {
        void *ops;
        pthread_join(t[i], &ops);
        total += (long)ops;
    }
    printf("%s,%d,%.0f\n", names[mode], threads, total / (double)seconds);
    return 0;
}
