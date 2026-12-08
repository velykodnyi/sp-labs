#include "kv.h"
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define T (5 * (1 + 4 % 3))
#define LINE 4200

static int ls, active, fds[1024];
static atomic_int stop;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;

static int handle(char *line, char *out)
{
    char *cmd = strtok(line, " "), *key = strtok(NULL, " "), *val = strtok(NULL, "");
    char v[4097];
    if (cmd && key && !val && !strcmp(cmd, "GET"))
        return kv_get(key, v, sizeof v) ? sprintf(out, "NOT_FOUND\n") : sprintf(out, "VALUE %s\n", v);
    if (cmd && key && val && !strcmp(cmd, "PUT"))
        return sprintf(out, kv_put(key, val) ? "ERR bad key or value\n" : "OK\n");
    return sprintf(out, "ERR usage: PUT <key> <value> | GET <key>\n");
}

static void *client(void *arg)
{
    int fd = (int)(long)arg, skip = 0;
    struct timeval tv = {T, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    char buf[LINE], out[LINE + 32];
    size_t used = 0;
    ssize_t n;
    for (;;) {
        n = recv(fd, buf + used, LINE - used, 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        used += n;
        char *start = buf, *nl;
        int olen = 0;
        while (olen >= 0 && (nl = memchr(start, '\n', buf + used - start))) {
            *nl = 0;
            if (!skip)
                olen = send(fd, out, handle(start, out), MSG_NOSIGNAL);
            skip = 0;
            start = nl + 1;
        }
        used -= start - buf;
        memmove(buf, start, used);
        if (used == LINE) {
            if (!skip)
                olen = send(fd, out, sprintf(out, "ERR line longer than %d bytes\n", LINE - 1), MSG_NOSIGNAL);
            skip = 1;
            used = 0;
        }
        if (olen < 0)
            break;
    }
    fprintf(stderr, "fd %d closed: %s\n", fd,
            n == 0 ? "end of stream" : errno == EAGAIN ? "idle timeout" : strerror(errno));
    pthread_mutex_lock(&mu);
    for (int i = 0; i < active; i++)
        if (fds[i] == fd)
            fds[i] = fds[--active];
    close(fd);
    pthread_mutex_unlock(&mu);
    return NULL;
}

static void *udp(void *arg)
{
    int s = (int)(long)arg;
    char b[64];
    struct sockaddr_in from;
    socklen_t len = sizeof from;
    for (ssize_t n; (n = recvfrom(s, b, sizeof b, 0, (struct sockaddr *)&from, &len)) >= 0; len = sizeof from)
        if (n >= 4 && !memcmp(b, "PING", 4))
            sendto(s, "PONG\n", 5, 0, (struct sockaddr *)&from, len);
    return NULL;
}

static void *signals(void *set)
{
    int sig;
    sigwait(set, &sig);
    stop = 1;
    shutdown(ls, SHUT_RD);
    return NULL;
}

int main(int argc, char **argv)
{
    int port = argc > 1 ? atoi(argv[1]) : 7000, one = 1;
    const char *file = argc > 2 ? argv[2] : "kv.data";
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGTERM);
    sigaddset(&set, SIGINT);
    pthread_sigmask(SIG_BLOCK, &set, NULL);
    kv_init(STRIPED);
    ls = socket(AF_INET, SOCK_STREAM, 0);
    int us = socket(AF_INET, SOCK_DGRAM, 0);
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(port)};
    if (bind(ls, (struct sockaddr *)&a, sizeof a) || listen(ls, 128) ||
        bind(us, (struct sockaddr *)&a, sizeof a)) {
        perror("kvserver");
        return 1;
    }
    pthread_t t;
    pthread_create(&t, NULL, udp, (void *)(long)us);
    pthread_create(&t, NULL, signals, &set);
    fprintf(stderr, "kvserver pid %d, port %d, idle timeout %d s\n", getpid(), port, T);
    while (!stop) {
        int c = accept(ls, NULL, NULL);
        if (c < 0) {
            usleep(10000);
            continue;
        }
        pthread_mutex_lock(&mu);
        if (active == 1024)
            close(c);
        else {
            fds[active++] = c;
            pthread_create(&t, NULL, client, (void *)(long)c);
            pthread_detach(t);
        }
        pthread_mutex_unlock(&mu);
    }
    close(ls);
    pthread_mutex_lock(&mu);
    fprintf(stderr, "signal: stop accepting, %d connections finish\n", active);
    for (int i = 0; i < active; i++)
        shutdown(fds[i], SHUT_RD);
    pthread_mutex_unlock(&mu);
    for (int i = 0; i < 500 && active; i++)
        usleep(10000);
    int rc = kv_save(file);
    fprintf(stderr, "saved to %s: %s\n", file, rc ? strerror(errno) : "ok");
    return rc != 0;
}
