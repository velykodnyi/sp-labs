#define _GNU_SOURCE
#include "kv.h"
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define HDR_MAX 8192
#define BODY_MAX 4096
#define IN_MAX (HDR_MAX + BODY_MAX)
#define OUT_MAX 16384
#define RESP_MAX (BODY_MAX + 256)

struct conn {
    size_t in_len, out_len, out_off;
    time_t last;
    int keep, events;
    char in[IN_MAX + 1], out[OUT_MAX];
};

static int idle_s = 10, threads_ls = -1, nconn, open_fd[65536];
static atomic_int stop;
static sigset_t sigs;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;

static const char *reason(int s)
{
    return s == 200 ? "OK" : s == 400 ? "Bad Request" : s == 404 ? "Not Found"
         : s == 405 ? "Method Not Allowed" : s == 413 ? "Content Too Large"
         : s == 431 ? "Request Header Fields Too Large" : "Not Implemented";
}

static size_t serve(char *in, size_t len, char *out, size_t *olen, int *keep)
{
    char *end = memmem(in, len, "\r\n\r\n", 4), method[8], path[256], ver[16], val[BODY_MAX + 1];
    size_t hlen = end ? (size_t)(end - in) + 4 : len;
    long clen = 0;
    int status = 0, k;
    const char *body = "";
    if (!end && len <= HDR_MAX)
        return 0;
    if (hlen > HDR_MAX)
        status = 431;
    else if (sscanf(in, "%7s %255s %15s", method, path, ver) != 3 || strncmp(ver, "HTTP/1.", 7))
        status = 400;
    k = !stop && !status && strcmp(ver, "HTTP/1.0");
    for (char *h = strstr(in, "\r\n"); !status && h && h < end; h = strstr(h + 2, "\r\n")) {
        char *e;
        if (!strncasecmp(h + 2, "Content-Length:", 15)) {
            clen = strtol(h + 17, &e, 10);
            if (clen < 0 || *e != '\r')
                status = 400;
        } else if (!strncasecmp(h + 2, "Transfer-Encoding:", 18)) {
            status = 501;
        } else if (!strncasecmp(h + 2, "Connection: close", 17)) {
            k = 0;
        }
    }
    if (!status && clen > BODY_MAX)
        status = 413;
    if (!status && len - hlen < (size_t)clen)
        return 0;
    size_t used = status ? hlen : hlen + clen;
    *keep = k && !status;
    if (status)
        body = "";
    else if (strncmp(path, "/key/", 5))
        status = 404;
    else if (!strcmp(method, "GET"))
        status = kv_get(path + 5, val, sizeof val) ? 404 : 200, body = val;
    else if (!strcmp(method, "PUT")) {
        memcpy(val, end + 4, clen);
        val[clen] = 0;
        status = kv_put(path + 5, val) ? 400 : 200;
    } else
        status = 405;
    if (status != 200)
        body = "";
    *olen = sprintf(out, "HTTP/1.1 %d %s\r\nContent-Length: %zu\r\nConnection: %s\r\n\r\n%s", status,
                    reason(status), strlen(body), *keep ? "keep-alive" : "close", body);
    return used;
}

static int listen_on(int nonblock)
{
    int s = socket(AF_INET, SOCK_STREAM | nonblock, 0), one = 1;
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(8088)};
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    setsockopt(s, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
    if (bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 4096)) {
        perror("httpkv");
        exit(1);
    }
    return s;
}

static void *conn_thread(void *arg)
{
    int fd = (int)(long)arg, keep = 1;
    struct timeval tv = {idle_s, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    char in[IN_MAX + 1], out[RESP_MAX];
    size_t len = 0, olen, used;
    while (keep) {
        while (keep && (used = serve(in, len, out, &olen, &keep)) > 0) {
            if (send(fd, out, olen, MSG_NOSIGNAL) != (ssize_t)olen)
                keep = 0;
            len -= used;
            memmove(in, in + used, len);
            in[len] = 0;
        }
        ssize_t n = keep ? recv(fd, in + len, IN_MAX - len, 0) : 0;
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        len += n;
        in[len] = 0;
    }
    pthread_mutex_lock(&mu);
    open_fd[fd] = 0;
    nconn--;
    close(fd);
    pthread_mutex_unlock(&mu);
    return NULL;
}

static void run_threads(void)
{
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 256 << 10);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    threads_ls = listen_on(0);
    while (!stop) {
        pthread_t t;
        int c = accept(threads_ls, NULL, NULL);
        if (c < 0)
            continue;
        pthread_mutex_lock(&mu);
        open_fd[c] = 1;
        nconn++;
        pthread_mutex_unlock(&mu);
        if (pthread_create(&t, &at, conn_thread, (void *)(long)c)) {
            pthread_mutex_lock(&mu);
            open_fd[c] = 0;
            nconn--;
            close(c);
            pthread_mutex_unlock(&mu);
        }
    }
    close(threads_ls);
    pthread_mutex_lock(&mu);
    for (int fd = 0; fd < 65536; fd++)
        if (open_fd[fd])
            shutdown(fd, SHUT_RD);
    pthread_mutex_unlock(&mu);
    for (int i = 0; i < 500 && nconn; i++)
        usleep(10000);
}

static int want(int ep, int fd, struct conn *c, int events)
{
    struct epoll_event ev = {.events = events, .data.fd = fd};
    if (c->events != events)
        epoll_ctl(ep, EPOLL_CTL_MOD, fd, &ev);
    c->events = events;
    return 0;
}

static int on_ready(int ep, int fd, struct conn *c)
{
    for (int got = 0;;) {
        while (c->out_off < c->out_len) {
            ssize_t w = send(fd, c->out + c->out_off, c->out_len - c->out_off, MSG_NOSIGNAL);
            if (w < 0)
                return errno == EAGAIN ? want(ep, fd, c, EPOLLOUT) : -1;
            c->out_off += w;
        }
        c->out_len = c->out_off = 0;
        if (!c->keep)
            return -1;
        size_t olen, used;
        while (c->keep && c->out_len + RESP_MAX <= OUT_MAX &&
               (used = serve(c->in, c->in_len, c->out + c->out_len, &olen, &c->keep)) > 0) {
            c->out_len += olen;
            c->in_len -= used;
            memmove(c->in, c->in + used, c->in_len);
            c->in[c->in_len] = 0;
        }
        if (c->out_len)
            continue;
        if (got)
            return want(ep, fd, c, EPOLLIN);
        ssize_t n = recv(fd, c->in + c->in_len, IN_MAX - c->in_len, 0);
        if (n < 0 && errno == EAGAIN)
            return want(ep, fd, c, EPOLLIN);
        if (n <= 0)
            return -1;
        c->in_len += n;
        c->in[c->in_len] = 0;
        c->last = time(NULL);
        got = 1;
    }
}

static void *event_loop(void *arg)
{
    struct conn **conns = calloc(65536, sizeof *conns);
    int ls = listen_on(SOCK_NONBLOCK), ep = epoll_create1(0), open = 0;
    struct epoll_event ev = {.events = EPOLLIN, .data.fd = ls}, evs[256];
    time_t scanned = 0;
    (void)arg;
    epoll_ctl(ep, EPOLL_CTL_ADD, ls, &ev);
    while (!stop || open) {
        if (stop && ls >= 0) {
            close(ls);
            ls = -1;
        }
        int n = epoll_wait(ep, evs, 256, stop ? 100 : 1000);
        time_t now = time(NULL);
        for (int i = 0; i < n; i++) {
            int fd = evs[i].data.fd, c;
            if (fd == ls) {
                while ((c = accept4(ls, NULL, NULL, SOCK_NONBLOCK)) >= 0) {
                    struct conn *k = conns[c] = malloc(sizeof *k);
                    k->in_len = k->out_len = k->out_off = 0;
                    k->last = now;
                    k->keep = 1;
                    k->events = EPOLLIN;
                    ev.data.fd = c;
                    epoll_ctl(ep, EPOLL_CTL_ADD, c, &ev);
                    open++;
                }
            } else if (on_ready(ep, fd, conns[fd]) < 0) {
                close(fd);
                free(conns[fd]);
                conns[fd] = NULL;
                open--;
            }
        }
        if (now == scanned && !stop)
            continue;
        scanned = now;
        for (int fd = 0; fd < 65536; fd++) {
            struct conn *c = conns[fd];
            if (c && (now - c->last >= idle_s || (stop && !c->in_len && !c->out_len))) {
                close(fd);
                free(c);
                conns[fd] = NULL;
                open--;
            }
        }
    }
    return NULL;
}

static void *on_signal(void *arg)
{
    int sig;
    (void)arg;
    sigwait(&sigs, &sig);
    stop = 1;
    if (threads_ls >= 0)
        shutdown(threads_ls, SHUT_RD);
    return NULL;
}

int main(int argc, char **argv)
{
    int threads = argc > 1 && !strcmp(argv[1], "threads");
    int loops = argc > 2 ? atoi(argv[2]) : 1;
    if (argc > 3)
        idle_s = atoi(argv[3]);
    sigemptyset(&sigs);
    sigaddset(&sigs, SIGTERM);
    sigaddset(&sigs, SIGINT);
    pthread_sigmask(SIG_BLOCK, &sigs, NULL);
    kv_init(STRIPED);
    pthread_t t[64];
    pthread_create(&t[0], NULL, on_signal, NULL);
    fprintf(stderr, "httpkv pid %d: %s, %d loop(s), idle timeout %d s\n", getpid(),
            threads ? "thread per connection" : "epoll", threads ? 0 : loops, idle_s);
    if (threads)
        run_threads();
    else {
        for (int i = 0; i < loops && i < 64; i++)
            pthread_create(&t[i], NULL, event_loop, NULL);
        for (int i = 0; i < loops && i < 64; i++)
            pthread_join(t[i], NULL);
    }
    int rc = kv_save("/tmp/httpkv.data");
    fprintf(stderr, "httpkv: stopped, data saved: %s\n", rc ? strerror(errno) : "ok");
    return rc != 0;
}
