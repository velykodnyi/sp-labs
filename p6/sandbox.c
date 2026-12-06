#define _GNU_SOURCE
#include <errno.h>
#include <net/if.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static char cg[64], *root, **cmd;
static int sync_pipe[2];
static pid_t child_pid;

static int put(const char *dir, const char *file, const char *fmt, long v)
{
    char path[128];
    snprintf(path, sizeof path, "%s/%s", dir, file);
    FILE *f = fopen(path, "w");
    if (!f)
        return -1;
    fprintf(f, fmt, v);
    return fclose(f);
}

static long get(const char *file, const char *key)
{
    char path[128], name[64];
    long v = -1, x;
    snprintf(path, sizeof path, "%s/%s", cg, file);
    FILE *f = fopen(path, "r");
    if (!f)
        return -1;
    if (!key && fscanf(f, "%ld", &v) != 1)
        v = -1;
    while (key && fscanf(f, "%63s %ld", name, &x) == 2)
        if (!strcmp(name, key))
            v = x;
    fclose(f);
    return v;
}

static int child(void *arg)
{
    char go;
    (void)arg;
    close(sync_pipe[1]);
    if (read(sync_pipe[0], &go, 1) != 1)
        _exit(1);
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    struct ifreq lo = {.ifr_name = "lo", .ifr_flags = IFF_UP};
    if (sethostname("sandbox", 7) || mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL) ||
        mount(root, root, NULL, MS_BIND | MS_REC, NULL) || chdir(root) ||
        syscall(SYS_pivot_root, ".", ".") || umount2(".", MNT_DETACH) || chdir("/") ||
#ifndef NO_PROC
        mount("proc", "/proc", "proc", 0, NULL) ||
#endif
        ioctl(s, SIOCSIFFLAGS, &lo)) {
        perror("sandbox: setup");
        _exit(1);
    }
    close(s);
    execvp(cmd[0], cmd);
    perror(cmd[0]);
    _exit(127);
}

static void on_signal(int sig)
{
    (void)sig;
    if (child_pid > 0)
        kill(child_pid, SIGKILL);
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
    long mem = 0, cpu = 0;
    int opt;
    while ((opt = getopt(argc, argv, "+m:c:")) != -1) {
        char *end;
        long v = optarg ? strtol(optarg, &end, 10) : 0;
        if (v <= 0 || *end || (opt == 'c' && v > 100 * sysconf(_SC_NPROCESSORS_ONLN)))
            goto usage;
        *(opt == 'm' ? &mem : &cpu) = v;
    }
    if (argc - optind < 2)
        goto usage;
    struct stat st;
    root = realpath(argv[optind], NULL);
    if (!root || stat(root, &st) || !S_ISDIR(st.st_mode)) {
        fprintf(stderr, "sandbox: %s is not a directory\n", argv[optind]);
        return 1;
    }
    cmd = argv + optind + 1;
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    put("/sys/fs/cgroup", "cgroup.subtree_control", "+cpu +memory", 0);
    snprintf(cg, sizeof cg, "/sys/fs/cgroup/sandbox-%d", getpid());
    if (mkdir(cg, 0755)) {
        perror(cg);
        return 1;
    }
    int rc = 1;
    if ((mem && put(cg, "memory.max", "%ldM", mem)) ||
        (cpu && put(cg, "cpu.max", "%ld 100000", cpu * 1000)) || pipe(sync_pipe)) {
        perror("sandbox: cgroup limits");
        goto out;
    }
    put(cg, "memory.swap.max", "%ld", 0);
    static char stack[1 << 20];
    double t0 = now();
    child_pid = clone(child, stack + sizeof stack,
                      CLONE_NEWPID | CLONE_NEWUTS | CLONE_NEWNS | CLONE_NEWNET | SIGCHLD, NULL);
    if (child_pid < 0) {
        perror("sandbox: clone");
        goto out;
    }
    close(sync_pipe[0]);
    if (put(cg, "cgroup.procs", "%ld", child_pid))
        perror("sandbox: cgroup.procs");
    else
        (void)!write(sync_pipe[1], "g", 1);
    close(sync_pipe[1]);
    int status;
    while (waitpid(child_pid, &status, 0) < 0 && errno == EINTR)
        ;
    if (WIFEXITED(status))
        fprintf(stderr, "sandbox: exit code %d\n", rc = WEXITSTATUS(status));
    else
        fprintf(stderr, "sandbox: killed by signal %d\n", (rc = 128 + WTERMSIG(status)) - 128);
    fprintf(stderr, "sandbox: %.2f s, usage_usec %ld, nr_throttled %ld, memory.peak %ld KiB, oom_kill %ld\n",
            now() - t0, get("cpu.stat", "usage_usec"), get("cpu.stat", "nr_throttled"),
            get("memory.peak", NULL) / 1024, get("memory.events", "oom_kill"));
out:
    while (rmdir(cg) && errno == EBUSY)
        usleep(10000);
    return rc;
usage:
    fprintf(stderr, "usage: sandbox [-m MiB] [-c percent] <rootfs> <command> [args]\n");
    return 1;
}
