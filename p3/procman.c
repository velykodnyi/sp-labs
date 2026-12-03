#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define T (2 + 4 % 3)
#define N 64

enum { FREE, RUNNING, STOPPING, EXITED };
static const char *state_name[] = {"free", "running", "stopping", "exited"};

struct proc {
    int state, restart;
    pid_t pid;
    double deadline;
    char *argv[17];
};

static struct proc ps[N];
static int used, sig_pipe[2];
static volatile sig_atomic_t quit;
static double t0;

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

static void say(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf("[%7.3f] ", now() - t0);
    vprintf(fmt, ap);
    putchar('\n');
    va_end(ap);
}

static void on_chld(int sig)
{
    int e = errno, ev[2];
    pid_t pid;
    (void)sig;
    while ((pid = waitpid(-1, &ev[1], WNOHANG)) > 0) {
        ev[0] = pid;
        (void)!write(sig_pipe[1], ev, sizeof ev);
    }
    errno = e;
}

static void on_term(int sig)
{
    (void)sig;
    quit = 1;
}

static void spawn(int id)
{
    struct proc *p = &ps[id];
    pid_t pid = fork();
    if (pid == 0) {
        signal(SIGTERM, SIG_DFL);
        execvp(p->argv[0], p->argv);
        perror(p->argv[0]);
        _exit(127);
    }
    if (pid < 0) {
        say("id %d: fork failed", id);
        p->state = EXITED;
        return;
    }
    p->pid = pid;
    p->state = RUNNING;
    say("id %d pid %d started: %s", id, pid, p->argv[0]);
}

static void stop(int id)
{
    struct proc *p = &ps[id];
    if (p->state != RUNNING)
        return;
    kill(p->pid, SIGTERM);
    p->state = STOPPING;
    p->deadline = now() + T;
    say("id %d pid %d: SIGTERM, SIGKILL in %d s", id, p->pid, T);
}

static void reaped(pid_t pid, int st)
{
    for (int i = 1; i <= used; i++) {
        struct proc *p = &ps[i];
        if (p->pid != pid || p->state == EXITED)
            continue;
        p->state = EXITED;
        if (WIFSIGNALED(st))
            say("id %d pid %d exited: signal %d", i, pid, WTERMSIG(st));
        else
            say("id %d pid %d exited: code %d", i, pid, WEXITSTATUS(st));
        if (p->restart && !quit) {
            p->restart = 0;
            spawn(i);
        }
        return;
    }
}

static int parse_id(int n, char **w)
{
    char *end;
    long id = n == 2 ? strtol(w[1], &end, 10) : 0;
    return n == 2 && *end == 0 && id >= 1 && id <= used ? (int)id : 0;
}

static void command(char *line)
{
    char *w[17];
    int n = 0;
    for (char *t = strtok(line, " \t\r"); t && n < 17; t = strtok(NULL, " \t\r"))
        w[n++] = t;
    if (n == 0)
        return;
    int id = parse_id(n, w);
    if (!strcmp(w[0], "start") && n >= 2 && n < 17 && used < N - 1) {
        id = ++used;
        for (int i = 1; i < n; i++)
            ps[id].argv[i - 1] = strdup(w[i]);
        spawn(id);
    } else if (!strcmp(w[0], "list") && n == 1) {
        for (int i = 1; i <= used; i++)
            say("id %d pid %d %s %s", i, ps[i].pid, state_name[ps[i].state], ps[i].argv[0]);
    } else if (!strcmp(w[0], "stop") && id && ps[id].state == RUNNING) {
        stop(id);
    } else if (!strcmp(w[0], "restart") && id) {
        if (ps[id].state == EXITED)
            spawn(id);
        else {
            ps[id].restart = 1;
            stop(id);
        }
    } else {
        say("error: bad command '%.40s' (%d words)", w[0], n);
    }
}

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "/tmp/procman.fifo";
    setvbuf(stdout, NULL, _IOLBF, 0);
    t0 = now();
    if (pipe2(sig_pipe, O_CLOEXEC | O_NONBLOCK))
        return 1;
    struct sigaction sa = {.sa_handler = on_chld, .sa_flags = SA_RESTART | SA_NOCLDSTOP};
    sigaction(SIGCHLD, &sa, NULL);
    sa.sa_handler = on_term;
    sigaction(SIGTERM, &sa, NULL);
    mkfifo(path, 0600);
    int fifo = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fifo < 0) {
        perror(path);
        return 1;
    }
    say("procman pid %d, fifo %s, T = %d s", getpid(), path, T);

    char line[256], buf[4096];
    size_t len = 0;
    int too_long = 0, stopping_all = 0;
    for (;;) {
        struct pollfd pf[2] = {{fifo, POLLIN, 0}, {sig_pipe[0], POLLIN, 0}};
        poll(pf, 2, 100);
        int ev[2];
        while (read(sig_pipe[0], ev, sizeof ev) == sizeof ev)
            reaped(ev[0], ev[1]);
        if (quit && !stopping_all) {
            stopping_all = 1;
            say("SIGTERM: stopping all workers");
            for (int i = 1; i <= used; i++) {
                ps[i].restart = 0;
                stop(i);
            }
        }
        ssize_t got;
        while (!quit && (got = read(fifo, buf, sizeof buf)) > 0)
            for (ssize_t i = 0; i < got; i++) {
                if (buf[i] == '\n') {
                    line[len] = 0;
                    if (too_long)
                        say("error: line longer than %zu bytes", sizeof line - 1);
                    else
                        command(line);
                    len = too_long = 0;
                } else if (len < sizeof line - 1) {
                    line[len++] = buf[i];
                } else {
                    too_long = 1;
                }
            }
        int alive = 0;
        for (int i = 1; i <= used; i++) {
            struct proc *p = &ps[i];
            if (p->state == STOPPING && now() > p->deadline) {
                say("id %d pid %d: alive %d s after SIGTERM, SIGKILL", i, p->pid, T);
                kill(p->pid, SIGKILL);
                p->deadline = 1e18;
            }
            alive += p->state == RUNNING || p->state == STOPPING;
        }
        if (quit && !alive)
            break;
    }
    unlink(path);
    say("all workers stopped, exit");
    return 0;
}
