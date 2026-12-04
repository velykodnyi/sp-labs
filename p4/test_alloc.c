#include "myalloc.h"
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    assert(my_malloc(0) == NULL);
    assert(my_malloc(SIZE_MAX) == NULL && errno == ENOMEM);
    char *a = my_malloc(100), *b = my_malloc(100), *c = my_malloc(100);
    assert((uintptr_t)a % 16 == 0 && b == a + 144 && c == b + 144);
    int local;
    assert(my_free(&local) == -1);
    assert(my_free(b + 16) == -1);
    assert(my_free(b + 3) == -1);
    assert(my_free(a) == 0 && my_free(c) == 0 && my_free(b) == 0);
    assert(my_free(b) == -1);
    assert(my_malloc(300) == a);
    char *big = my_malloc(1 << 20);
    memset(big, 1, 1 << 20);
    assert(my_free(big) == 0 && my_free(big) == -1);

    enum { SLOTS = 1000 };
    static unsigned char *p[SLOTS];
    static size_t len[SLOTS];
    int ops = argc > 1 ? atoi(argv[1]) : 100000;
    srand(1);
    for (int i = 0; i < ops; i++) {
        int k = rand() % SLOTS;
        if (p[k]) {
            for (size_t j = 0; j < len[k]; j++)
                assert(p[k][j] == (unsigned char)k);
            assert(my_free(p[k]) == 0);
        }
        len[k] = rand() % 3 ? 1 + rand() % 512 : 1 + rand() % 200000;
        p[k] = my_malloc(len[k]);
        memset(p[k], k, len[k]);
    }
    for (int k = 0; k < SLOTS; k++)
        my_free(p[k]);
    puts("all tests passed");
    return 0;
}
