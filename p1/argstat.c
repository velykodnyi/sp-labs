#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    if (argc != 5)
        return 1;
    long sum = 0;
    for (int i = 1; i < argc; i++) {
        char *end;
        long v = strtol(argv[i], &end, 10);
        if (end == argv[i] || *end)
            return 2;
        sum += v;
    }
    int pid = getpid();
#ifdef USE_PRINTF
    printf("sum=%ld pid=%d\n", sum, pid);
#else
    char s[64];
    int n = snprintf(s, sizeof s, "sum=%ld pid=%d\n", sum, pid);
#ifdef USE_SYSCALL
    syscall(SYS_write, 1, s, n);
#else
    write(1, s, n);
#endif
#endif
    return 0;
}
