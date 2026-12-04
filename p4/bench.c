#include "myalloc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e9 + t.tv_nsec;
}

int main(int argc, char **argv)
{
    int mine = argc > 1 && !strcmp(argv[1], "my");
    long n = argc > 2 ? atol(argv[2]) : 10000;
    void *(*alloc)(size_t) = mine ? my_malloc : malloc;
    void (*release)(void *) = mine ? (void (*)(void *))my_free : free;
    void **p = malloc(n * sizeof *p);
    srand(42);
    fputs("@@start\n", stderr);
    double t0 = now();
    for (long i = 0; i < n; i++) {
        p[i] = alloc(i % 64 ? 16 + rand() % 497 : 4096);
        memset(p[i], 1, 8);
    }
    double t1 = now();
    if (argc > 3) {
        char *big = alloc(32 << 20);
        big[0] = 1;
        char cmd[128];
        snprintf(cmd, sizeof cmd, "grep -E 'VmSize|VmRSS' /proc/%d/status; pmap -x %d | tail -1",
                 getpid(), getpid());
        if (system(cmd)) {}
        release(big);
    }
    double t2 = now();
    for (long i = n - 1; i >= 0; i -= 2)
        release(p[i]);
    for (long i = n - 2; i >= 0; i -= 2)
        release(p[i]);
    double t3 = now();
    fputs("@@end\n", stderr);
    printf("%-4s N=%ld malloc %.1f ns, free %.1f ns\n", mine ? "my" : "libc", n,
           (t1 - t0) / n, (t3 - t2) / n);
    return 0;
}
