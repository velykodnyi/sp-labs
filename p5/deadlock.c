#include "kv.h"
#include <pthread.h>
#include <stdio.h>

static void *swapper(void *arg)
{
    const char **k = arg;
    for (int i = 0; i < 100000; i++)
        kv_swap(k[0], k[1]);
    return NULL;
}

int main(void)
{
    const char *ab[] = {"alice", "bob"}, *ba[] = {"bob", "alice"};
    pthread_t t1, t2;
    char a[8], b[8];
    kv_init(STRIPED);
    kv_put("alice", "A");
    kv_put("bob", "B");
    pthread_create(&t1, NULL, swapper, ab);
    pthread_create(&t2, NULL, swapper, ba);
    pthread_join(t1, NULL);
    pthread_join(t2, NULL);
    kv_get("alice", a, sizeof a);
    kv_get("bob", b, sizeof b);
    printf("finished: alice=%s bob=%s\n", a, b);
    return 0;
}
