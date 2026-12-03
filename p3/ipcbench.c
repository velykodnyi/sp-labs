#include <fcntl.h>
#include <mqueue.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define SIZE 32
#define ROUNDS 20000
#define MSGS 100000

static int use_mq, fd[2][2];
static mqd_t mq[2];

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

static void snd(int ch, char *m)
{
    if (use_mq ? mq_send(mq[ch], m, SIZE, 0) != 0 : write(fd[ch][1], m, SIZE) != SIZE)
        exit(1);
}

static void rcv(int ch, char *m)
{
    if (use_mq) {
        if (mq_receive(mq[ch], m, 64, NULL) != SIZE)
            exit(1);
        return;
    }
    for (int got = 0; got < SIZE;) {
        ssize_t n = read(fd[ch][0], m + got, SIZE - got);
        if (n <= 0)
            exit(1);
        got += n;
    }
}

static void bench(void)
{
    struct mq_attr a = {.mq_maxmsg = 10, .mq_msgsize = SIZE};
    for (int i = 0; i < 2; i++) {
        char name[32];
        snprintf(name, sizeof name, "/ipcbench%d.%d", i, getpid());
        if (use_mq ? (mq[i] = mq_open(name, O_CREAT | O_RDWR, 0600, &a)) == (mqd_t)-1
                   : pipe(fd[i]) != 0)
            exit(1);
        if (use_mq)
            mq_unlink(name);
    }
    char m[64] = "message";
    if (fork() == 0) {
        for (int i = 0; i < ROUNDS; i++) {
            rcv(0, m);
            snd(1, m);
        }
        for (int i = 0; i < MSGS; i++)
            rcv(0, m);
        snd(1, m);
        _exit(0);
    }
    double t = now();
    for (int i = 0; i < ROUNDS; i++) {
        snd(0, m);
        rcv(1, m);
    }
    double latency = (now() - t) / ROUNDS / 2;
    t = now();
    for (int i = 0; i < MSGS; i++)
        snd(0, m);
    rcv(1, m);
    double rate = MSGS / (now() - t);
    wait(NULL);
    printf("%-4s latency %.2f us, throughput %.0f msg/s\n", use_mq ? "mq" : "pipe",
           latency * 1e6, rate);
}

int main(void)
{
    bench();
    use_mq = 1;
    bench();
    return 0;
}
