#include "myalloc.h"
#include <errno.h>
#include <stdint.h>
#include <sys/mman.h>

#define ARENA (1 << 20)
#define LARGE (128 << 10)
#define USED 0xA110CA7E
#define FREE 0xF4EEB10C

typedef struct block {
    size_t size, prev_size;
    uint32_t magic, first;
    struct block *next, *prev;
} block;

#define HDR 32
#define MIN 48

static block *free_list;
static struct { char *base; size_t len; } maps[4096];
static int nmaps;

static block *after(block *b) { return (block *)((char *)b + b->size); }

static void push(block *b)
{
    b->magic = FREE;
    b->prev = NULL;
    b->next = free_list;
    if (free_list)
        free_list->prev = b;
    free_list = b;
}

static void unlink_free(block *b)
{
    if (b->prev)
        b->prev->next = b->next;
    else
        free_list = b->next;
    if (b->next)
        b->next->prev = b->prev;
}

static void *map(size_t len)
{
    if (nmaps == 4096)
        return NULL;
    char *p = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED)
        return NULL;
    maps[nmaps].base = p;
    maps[nmaps++].len = len;
    return p;
}

void *my_malloc(size_t n)
{
    if (n == 0)
        return NULL;
    if (n > ((size_t)1 << 40)) {
        errno = ENOMEM;
        return NULL;
    }
    size_t need = (n + HDR + 15) & ~(size_t)15;
    if (need >= LARGE) {
        size_t len = (need + 4095) & ~(size_t)4095;
        block *b = map(len);
        if (!b) {
            errno = ENOMEM;
            return NULL;
        }
        *b = (block){len, 0, USED, 2, 0, 0};
        return (char *)b + HDR;
    }
    block *b = free_list;
    while (b && b->size < need)
        b = b->next;
    if (!b) {
        b = map(ARENA);
        if (!b) {
            errno = ENOMEM;
            return NULL;
        }
        *b = (block){ARENA - MIN, 0, 0, 1, 0, 0};
        *after(b) = (block){0, b->size, USED, 0, 0, 0};
        push(b);
    }
    unlink_free(b);
    if (b->size - need >= MIN) {
        block *rest = (block *)((char *)b + need);
        *rest = (block){b->size - need, need, 0, 0, 0, 0};
        after(rest)->prev_size = rest->size;
        b->size = need;
        push(rest);
    }
    b->magic = USED;
    return (char *)b + HDR;
}

int my_free(void *p)
{
    if (!p)
        return 0;
    int m = 0;
    while (m < nmaps && !((char *)p >= maps[m].base + HDR &&
                          (char *)p < maps[m].base + maps[m].len - HDR))
        m++;
    block *b = (block *)((char *)p - HDR);
    if (m == nmaps || (uintptr_t)p % 16 || b->magic != USED)
        return -1;
    if (b->first == 2) {
        if ((char *)b != maps[m].base)
            return -1;
        munmap(b, b->size);
        maps[m] = maps[--nmaps];
        return 0;
    }
    block *nx = after(b);
    if (nx->magic == FREE) {
        unlink_free(nx);
        b->size += nx->size;
    }
    if (!b->first) {
        block *pv = (block *)((char *)b - b->prev_size);
        if (pv->magic == FREE) {
            unlink_free(pv);
            pv->size += b->size;
            b->magic = 0;
            b = pv;
        }
    }
    after(b)->prev_size = b->size;
    push(b);
    return 0;
}
