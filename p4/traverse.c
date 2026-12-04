#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct node {
    struct node *next;
    long value;
};

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "seq";
    size_t n = (256u << 20) / sizeof(struct node);
    struct node *a = malloc(n * sizeof *a);
    size_t *perm = malloc(n * sizeof *perm);
    for (size_t i = 0; i < n; i++)
        perm[i] = i;
    srand(7);
    if (!strcmp(mode, "chase"))
        for (size_t i = n - 1; i > 0; i--) {
            size_t j = ((size_t)rand() * RAND_MAX + rand()) % (i + 1), t = perm[i];
            perm[i] = perm[j];
            perm[j] = t;
        }
    for (size_t i = 0; i < n; i++) {
        a[perm[i]].next = &a[perm[(i + 1) % n]];
        a[perm[i]].value = i;
    }
    if (argc > 2)
        return 0;
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    long sum = 0;
    struct node *p = &a[perm[0]];
    for (size_t i = 0; i < n; i++, p = p->next)
        sum += p->value;
    clock_gettime(CLOCK_MONOTONIC, &t1);
    double s = t1.tv_sec - t0.tv_sec + (t1.tv_nsec - t0.tv_nsec) / 1e9;
    printf("%s: %zu nodes, %.2f ns/node (sum %ld)\n", mode, n, s * 1e9 / n, sum);
    return 0;
}
