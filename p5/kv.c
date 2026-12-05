#include "kv.h"
#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BUCKETS 4096
#define STRIPES 64

struct entry {
    struct entry *next;
    char *val;
    char key[33];
};

static struct entry *table[BUCKETS];
static int mode;
static pthread_mutex_t global = PTHREAD_MUTEX_INITIALIZER;
static struct { pthread_mutex_t m; } __attribute__((aligned(64))) stripe[STRIPES];

void kv_init(int m)
{
    mode = m;
    for (int i = 0; i < STRIPES; i++)
        pthread_mutex_init(&stripe[i].m, NULL);
}

static int bucket(const char *key)
{
    size_t n = 0;
    while (key[n] && n <= 32)
        if (!isalnum((unsigned char)key[n++]))
            return -1;
    if (n == 0 || n > 32)
        return -1;
    unsigned h = 2166136261u;
    for (size_t i = 0; i < n; i++)
        h = (h ^ (unsigned char)key[i]) * 16777619u;
    return h % BUCKETS;
}

static pthread_mutex_t *lock_of(int b)
{
    return mode == GLOBAL ? &global : &stripe[b % STRIPES].m;
}

static void lock(int b)
{
    if (mode != NONE)
        pthread_mutex_lock(lock_of(b));
}

static void unlock(int b)
{
    if (mode != NONE)
        pthread_mutex_unlock(lock_of(b));
}

static struct entry *find(int b, const char *key)
{
    struct entry *e = table[b];
    while (e && strcmp(e->key, key))
        e = e->next;
    return e;
}

static int update(const char *key, const char *val, long delta)
{
    int b = bucket(key);
    if (b < 0 || (val && strlen(val) > 4096))
        return -1;
    struct entry *fresh = calloc(1, sizeof *fresh);
    strcpy(fresh->key, key);
    char *copy = val ? strdup(val) : malloc(24), *old;
    lock(b);
    struct entry *e = find(b, key);
    if (!e) {
        e = fresh;
        e->next = table[b];
        table[b] = e;
        fresh = NULL;
    }
    old = e->val;
    if (!val)
        snprintf(copy, 24, "%ld", (old ? atol(old) : 0) + delta);
    e->val = copy;
    unlock(b);
    free(old);
    free(fresh);
    return 0;
}

int kv_put(const char *key, const char *val) { return update(key, val, 0); }
int kv_add(const char *key, long delta) { return update(key, NULL, delta); }

int kv_get(const char *key, char *buf, size_t cap)
{
    int b = bucket(key);
    if (b < 0)
        return -1;
    lock(b);
    struct entry *e = find(b, key);
    if (e)
        snprintf(buf, cap, "%s", e->val);
    unlock(b);
    return e ? 0 : -1;
}

int kv_save(const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f)
        return -1;
    for (int b = 0; b < BUCKETS; b++) {
        lock(b);
        for (struct entry *e = table[b]; e; e = e->next)
            fprintf(f, "%s %s\n", e->key, e->val);
        unlock(b);
    }
    return fclose(f);
}

int kv_swap(const char *a, const char *b)
{
    int ba = bucket(a), bb = bucket(b);
    if (ba < 0 || bb < 0)
        return -1;
    pthread_mutex_t *first = lock_of(ba), *second = lock_of(bb);
#ifndef DEADLOCK
    if (first > second) {
        first = lock_of(bb);
        second = lock_of(ba);
    }
#endif
    pthread_mutex_lock(first);
    if (second != first)
        pthread_mutex_lock(second);
    struct entry *ea = find(ba, a), *eb = find(bb, b);
    if (ea && eb) {
        char *t = ea->val;
        ea->val = eb->val;
        eb->val = t;
    }
    if (second != first)
        pthread_mutex_unlock(second);
    pthread_mutex_unlock(first);
    return ea && eb ? 0 : -1;
}
