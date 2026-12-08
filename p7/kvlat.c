#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
    int n = argc > 1 ? atoi(argv[1]) : 1000, one = 1;
    int split = argc > 2 && strchr(argv[2], 's'), nodelay = argc > 2 && strchr(argv[2], 'n');
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(7000),
                            .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    if (connect(fd, (struct sockaddr *)&a, sizeof a)) {
        perror("connect");
        return 1;
    }
    if (nodelay)
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    char buf[256];
    send(fd, "PUT lat 1\n", 10, 0);
    recv(fd, buf, sizeof buf, 0);
    double t0 = now();
    for (int i = 0; i < n; i++) {
        if (split) {
            send(fd, "GET ", 4, 0);
            send(fd, "lat\n", 4, 0);
        } else {
            send(fd, "GET lat\n", 8, 0);
        }
        recv(fd, buf, sizeof buf, 0);
    }
    printf("%d GET%s%s: mean %.1f us\n", n, split ? ", split in 2 sends" : "",
           nodelay ? ", TCP_NODELAY" : "", (now() - t0) / n * 1e6);
    return 0;
}
