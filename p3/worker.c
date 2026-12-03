#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static volatile sig_atomic_t term;

static void on_term(int sig)
{
    (void)sig;
    term = 1;
}

int main(int argc, char **argv)
{
    int cleanup_ms = argc > 1 ? atoi(argv[1]) : 0;
    int life_s = argc > 2 ? atoi(argv[2]) : -1;
    setvbuf(stdout, NULL, _IOLBF, 0);
    signal(SIGTERM, on_term);
    for (int t = 0; life_s < 0 || t < life_s * 10; t++) {
        if (term) {
            printf("  [worker %d] SIGTERM: cleanup %d ms\n", getpid(), cleanup_ms);
            usleep(cleanup_ms * 1000);
            printf("  [worker %d] clean exit\n", getpid());
            return 0;
        }
        usleep(100000);
    }
    return 0;
}
