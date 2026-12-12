#define _GNU_SOURCE
#include "kv.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define DELTA (100 * (1 + 4 % 3))
#define DEAD (5 * DELTA)
#define MAXLOG 200000
#define BATCH 64

enum { FOLLOWER, CANDIDATE, LEADER };
static const char *role_name[] = {"follower", "candidate", "leader"};

struct entry {
    long term;
    off_t end;
    char key[33], val[65], hash[65];
};

static struct entry *wal;
static long last, commit, applied, term, next_idx[3], match_idx[3], asked[3];
static int role, voted = -1, leader = -1, votes, walfd, statefd, port[3], health[3], behind = 1;
static char id[3];
static long long heard[3], leader_contact, timeout_ms;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER, kick = PTHREAD_COND_INITIALIZER;

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
#define ROR(x, n) ((x) >> (n) | (x) << (32 - (n)))

static void sha256_hex(const char *msg, char out[65])
{
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                     0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    size_t len = strlen(msg), total = (len + 72) / 64 * 64;
    unsigned char m[512] = {0};
    memcpy(m, msg, len);
    m[len] = 0x80;
    for (int i = 0; i < 8; i++)
        m[total - 1 - i] = (uint64_t)len * 8 >> (8 * i);
    for (size_t off = 0; off < total; off += 64) {
        uint32_t w[64], a[8];
        for (int i = 0; i < 16; i++)
            w[i] = (uint32_t)m[off + 4 * i] << 24 | m[off + 4 * i + 1] << 16 | m[off + 4 * i + 2] << 8 | m[off + 4 * i + 3];
        for (int i = 16; i < 64; i++)
            w[i] = w[i - 16] + (ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] +
                   (ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ w[i - 2] >> 10);
        memcpy(a, h, sizeof a);
        for (int i = 0; i < 64; i++) {
            uint32_t t1 = a[7] + (ROR(a[4], 6) ^ ROR(a[4], 11) ^ ROR(a[4], 25)) +
                          ((a[4] & a[5]) ^ (~a[4] & a[6])) + K[i] + w[i];
            uint32_t t2 = (ROR(a[0], 2) ^ ROR(a[0], 13) ^ ROR(a[0], 22)) +
                          ((a[0] & a[1]) ^ (a[0] & a[2]) ^ (a[1] & a[2]));
            memmove(a + 1, a, 7 * sizeof *a);
            a[4] += t1;
            a[0] = t1 + t2;
        }
        for (int i = 0; i < 8; i++)
            h[i] += a[i];
    }
    for (int i = 0; i < 8; i++)
        sprintf(out + 8 * i, "%08x", h[i]);
}

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}

static void say(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf("[%lld] %c ", now_ms(), id[0]);
    vprintf(fmt, ap);
    putchar('\n');
    va_end(ap);
}

static void chain_hash(long i, struct entry *e)
{
    char buf[256];
    snprintf(buf, sizeof buf, "%s %ld %ld %s %s", wal[i - 1].hash, i, e->term, e->key, e->val);
    sha256_hex(buf, e->hash);
}

static void append_entry(struct entry *e)
{
    char line[256];
    int len = snprintf(line, sizeof line, "%ld %ld %s %s %s\n", last + 1, e->term, e->key, e->val, e->hash);
    e->end = wal[last].end + len;
    wal[++last] = *e;
    if (write(walfd, line, len) != len || fdatasync(walfd))
        say("WAL write failed");
}

static void truncate_from(long i)
{
    say("dropping entries %ld..%ld", i, last);
    last = i - 1;
    if (ftruncate(walfd, wal[last].end))
        say("WAL truncate failed");
}

static void save_state(void)
{
    char s[32];
    int len = snprintf(s, sizeof s, "%20ld %3d\n", term, voted);
    if (pwrite(statefd, s, len, 0) != len || fdatasync(statefd))
        say("state write failed");
}

static void apply(void)
{
    while (applied < commit) {
        applied++;
        kv_put(wal[applied].key, wal[applied].val);
    }
    pthread_cond_broadcast(&changed);
}

static void see_term(long t, int from)
{
    if (t <= term)
        return;
    if (role == LEADER)
        say("term %ld from %c: step down", t, id[from]);
    term = t;
    voted = -1;
    leader = -1;
    role = FOLLOWER;
    save_state();
}

static void become_leader(void)
{
    role = LEADER;
    leader = 0;
    for (int p = 1; p < 3; p++) {
        next_idx[p] = last + 1;
        match_idx[p] = 0;
    }
    say("leader for term %ld (%d votes), last %ld", term, votes, last);
    struct entry e = {.term = term, .key = "leader", .val = {id[0]}};
    chain_hash(last + 1, &e);
    append_entry(&e);
    pthread_cond_broadcast(&kick);
}

static void advance_commit(void)
{
    for (long i = last; i > commit && wal[i].term == term; i--)
        if ((match_idx[1] >= i) + (match_idx[2] >= i) >= 1) {
            commit = i;
            apply();
            return;
        }
}

static struct sockaddr_in addr_of(int p, int with_port)
{
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(with_port ? port[p] : 0)};
    a.sin_addr.s_addr = htonl(0x7f00000a + port[p] % 10);
    return a;
}

static int rpc(int p, const char *req, char *resp, size_t cap)
{
    int s = socket(AF_INET, SOCK_STREAM, 0), ok = 0;
    struct timeval tv = {0, 2 * DELTA * 1000};
    struct sockaddr_in me = addr_of(0, 0), to = addr_of(p, 1);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    if (!bind(s, (struct sockaddr *)&me, sizeof me) && !connect(s, (struct sockaddr *)&to, sizeof to) &&
        send(s, req, strlen(req), MSG_NOSIGNAL) == (ssize_t)strlen(req)) {
        size_t len = 0;
        ssize_t n;
        while (len < cap - 1 && (n = recv(s, resp + len, cap - 1 - len, 0)) > 0) {
            len += n;
            resp[len] = 0;
            if (memchr(resp, '\n', len)) {
                ok = 1;
                break;
            }
        }
    }
    close(s);
    return ok ? 0 : -1;
}

static void *peer_loop(void *arg)
{
    int p = (int)(long)arg, failed = 0;
    static __thread char req[BATCH * 200 + 128];
    char resp[128];
    for (;;) {
        pthread_mutex_lock(&mu);
        if (failed || role != LEADER || next_idx[p] > last) {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_nsec += DELTA * 1000000L;
            ts.tv_sec += ts.tv_nsec / 1000000000;
            ts.tv_nsec %= 1000000000;
            pthread_cond_timedwait(&kick, &mu, &ts);
        }
        long t = term;
        int r = role;
        if (r == LEADER) {
            long prev = next_idx[p] - 1, k = last - prev < BATCH ? last - prev : BATCH;
            int len = sprintf(req, "APPEND %ld %c %ld %s %ld %ld\n", term, id[0], prev, wal[prev].hash, commit, k);
            for (long i = prev + 1; i <= prev + k; i++)
                len += sprintf(req + len, "%ld %s %s %s\n", wal[i].term, wal[i].key, wal[i].val, wal[i].hash);
        } else if (r == CANDIDATE && asked[p] != term) {
            sprintf(req, "VOTE %ld %c %ld %ld\n", term, id[0], last, wal[last].term);
        } else {
            sprintf(req, "PING %ld %c\n", term, id[0]);
        }
        pthread_mutex_unlock(&mu);
        failed = rpc(p, req, resp, sizeof resp) != 0;
        if (failed)
            continue;
        long rt = 0, got = 0;
        char res[16] = "";
        sscanf(resp, "%ld %15s %ld", &rt, res, &got);
        pthread_mutex_lock(&mu);
        heard[p] = now_ms();
        see_term(rt, p);
        if (r == LEADER && role == LEADER && term == t) {
            if (!strcmp(res, "ok")) {
                match_idx[p] = got;
                next_idx[p] = got + 1;
                advance_commit();
            } else if (!strcmp(res, "fail")) {
                next_idx[p] = got + 1 < next_idx[p] ? got + 1 : next_idx[p] - 1;
                if (next_idx[p] < 1)
                    next_idx[p] = 1;
            }
        } else if (r == CANDIDATE && role == CANDIDATE && term == t && res[0]) {
            asked[p] = t;
            if (!strcmp(res, "granted") && ++votes >= 2)
                become_leader();
        }
        pthread_mutex_unlock(&mu);
    }
    return NULL;
}

static int peer_index(char c)
{
    return c == id[1] ? 1 : c == id[2] ? 2 : 0;
}

static void handle_rpc(char *msg, char *out)
{
    char type[8], from, hash[65];
    long t, a, b, c;
    if (sscanf(msg, "%7s %ld %c", type, &t, &from) != 3 || !peer_index(from))
        return (void)sprintf(out, "%ld bad\n", term);
    int p = peer_index(from);
    heard[p] = now_ms();
    see_term(t, p);
    if (!strcmp(type, "VOTE") && sscanf(msg, "%*s %*d %*c %ld %ld", &a, &b) == 2) {
        int up_to_date = b > wal[last].term || (b == wal[last].term && a >= last);
        int grant = t == term && (voted < 0 || voted == p) && up_to_date;
        if (grant) {
            voted = p;
            save_state();
            leader_contact = now_ms();
            say("vote for %c in term %ld", from, term);
        }
        return (void)sprintf(out, "%ld %s\n", term, grant ? "granted" : "denied");
    }
    if (strcmp(type, "APPEND") || sscanf(msg, "%*s %*d %*c %ld %64s %ld %ld", &a, hash, &b, &c) != 4)
        return (void)sprintf(out, "%ld\n", term);
    if (t < term)
        return (void)sprintf(out, "%ld fail %ld\n", term, last);
    role = FOLLOWER;
    leader_contact = now_ms();
    if (leader != p) {
        leader = p;
        say("following leader %c in term %ld", from, term);
    }
    if (a > last || strcmp(wal[a].hash, hash))
        return (void)sprintf(out, "%ld fail %ld\n", term, a - 1 < last ? a - 1 : last);
    if (a + c >= MAXLOG - 1)
        return (void)sprintf(out, "%ld fail %ld\n", term, last);
    char *line = strchr(msg, '\n') + 1;
    for (long i = a + 1; i <= a + c; i++, line = strchr(line, '\n') + 1) {
        struct entry e;
        char want[65];
        sscanf(line, "%ld %32s %64s %64s", &e.term, e.key, e.val, want);
        if (i <= last && !strcmp(wal[i].hash, want))
            continue;
        chain_hash(i, &e);
        if (strcmp(e.hash, want)) {
            say("entry %ld from %c rejected: hash does not continue the chain", i, from);
            return (void)sprintf(out, "%ld fail %ld\n", term, i - 1);
        }
        if (i <= last)
            truncate_from(i);
        append_entry(&e);
    }
    if (b > commit) {
        commit = b < a + c ? b : a + c;
        apply();
    }
    if (behind && commit == b) {
        behind = 0;
        say("caught up: commit %ld, last %ld, hash %.12s", commit, last, wal[last].hash);
    }
    sprintf(out, "%ld ok %ld\n", term, a + c);
}

static int valid(const char *s, size_t max)
{
    size_t n = strlen(s);
    for (size_t i = 0; i < n; i++)
        if (!isalnum((unsigned char)s[i]))
            return 0;
    return n && n <= max;
}

static int handle_http(char *req, char *body, char *out)
{
    char method[8], path[128], resp[256];
    int code = 200;
    sscanf(req, "%7s %127s", method, path);
    if (!strcmp(path, "/status")) {
        snprintf(resp, sizeof resp, "%c %s term %ld last %ld commit %ld leader %c hash %.12s pid %d\n", id[0],
                 role_name[role], term, last, commit, leader < 0 ? '-' : id[leader], wal[commit].hash, getpid());
    } else if (strncmp(path, "/key/", 5)) {
        code = 404, strcpy(resp, "no such path\n");
    } else if (!strcmp(method, "GET")) {
        if (kv_get(path + 5, resp, sizeof resp - 1))
            code = 404, strcpy(resp, "not found");
        strcat(resp, "\n");
    } else if (role != LEADER) {
        code = 421;
        if (leader < 0)
            snprintf(resp, sizeof resp, "not leader, leader unknown\n");
        else
            snprintf(resp, sizeof resp, "not leader, leader %c at 127.0.0.1%d:%d\n", id[leader], port[leader] % 10, port[leader]);
    } else if (!valid(path + 5, 32) || !valid(body, 64) || last + 1 >= MAXLOG) {
        code = 400, strcpy(resp, "key: 1-32, value: 1-64 letters or digits\n");
    } else {
        struct entry e = {.term = term};
        strcpy(e.key, path + 5);
        strcpy(e.val, body);
        chain_hash(last + 1, &e);
        append_entry(&e);
        long i = last, t = term, deadline = now_ms() + 2000;
        pthread_cond_broadcast(&kick);
        while (commit < i && role == LEADER && term == t && now_ms() < deadline) {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_sec += 1;
            pthread_cond_timedwait(&changed, &mu, &ts);
        }
        if (commit >= i && wal[i].term == t) {
            snprintf(resp, sizeof resp, "committed %ld\n", i);
            say("write %ld committed: PUT %s", i, e.key);
        } else {
            code = 503, snprintf(resp, sizeof resp, "not committed\n");
        }
    }
    return sprintf(out, "HTTP/1.1 %d %s\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n%s", code,
                   code == 200 ? "OK" : "Error", strlen(resp), resp);
}

static int complete(const char *buf)
{
    const char *body = strstr(buf, "\r\n\r\n"), *cl = strcasestr(buf, "Content-Length:");
    long k = 0, lines = 0;
    if (!strncmp(buf, "GET ", 4) || !strncmp(buf, "PUT ", 4))
        return body && strlen(body + 4) >= (size_t)(cl ? atol(cl + 15) : 0);
    sscanf(buf, "APPEND %*d %*c %*d %*s %*d %ld", &k);
    for (const char *p = buf; (p = strchr(p, '\n')); p++)
        lines++;
    return lines > k;
}

static void *serve(void *arg)
{
    int fd = (int)(long)arg;
    static __thread char buf[BATCH * 200 + 256];
    char out[512];
    size_t len = 0;
    ssize_t n;
    struct timeval tv = {2, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    while (len < sizeof buf - 1 && (n = recv(fd, buf + len, sizeof buf - 1 - len, 0)) > 0) {
        len += n;
        buf[len] = 0;
        if (!complete(buf))
            continue;
        char *body = strstr(buf, "\r\n\r\n");
        pthread_mutex_lock(&mu);
        if (body)
            n = handle_http(buf, body + 4, out);
        else {
            handle_rpc(buf, out);
            n = strlen(out);
        }
        pthread_mutex_unlock(&mu);
        send(fd, out, n, MSG_NOSIGNAL);
        break;
    }
    close(fd);
    return NULL;
}

static void *accept_loop(void *arg)
{
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    for (;;) {
        pthread_t t;
        int c = accept((int)(long)arg, NULL, NULL);
        if (c >= 0 && pthread_create(&t, &at, serve, (void *)(long)c))
            close(c);
    }
    return NULL;
}

static void tick(void)
{
    pthread_mutex_lock(&mu);
    long long now = now_ms();
    for (int p = 1; p < 3; p++) {
        long long age = now - heard[p];
        int h = age > DEAD ? 2 : age > 2 * DELTA;
        if (h && !health[p])
            say("suspect %c: no heartbeat for %lld ms", id[p], age);
        if (h == 2 && health[p] < 2)
            say("%c declared dead: no heartbeat for %lld ms", id[p], age);
        if (!h && health[p])
            say("%c alive again", id[p]);
        health[p] = h;
    }
    if (role != LEADER && now - leader_contact > timeout_ms) {
        term++;
        role = CANDIDATE;
        voted = 0;
        votes = 1;
        leader = -1;
        save_state();
        say("no leader for %lld ms: candidate in term %ld", now - leader_contact, term);
        leader_contact = now;
        timeout_ms = DEAD + rand() % (2 * DELTA);
        pthread_cond_broadcast(&kick);
    }
    pthread_mutex_unlock(&mu);
}

int main(int argc, char **argv)
{
    char peers[64] = "", path[64];
    for (int i = 1; i + 1 < argc; i += 2)
        if (!strcmp(argv[i], "--id"))
            id[0] = argv[i + 1][0];
        else if (!strcmp(argv[i], "--port"))
            port[0] = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--peers"))
            snprintf(peers, sizeof peers, "%s", argv[i + 1]);
    if (!id[0] || !port[0] || sscanf(peers, "%c=%d,%c=%d", &id[1], &port[1], &id[2], &port[2]) != 4) {
        fprintf(stderr, "usage: node --id A --port 9001 --peers B=9002,C=9003\n");
        return 2;
    }
    mkdir("logs", 0755);
    mkdir("data", 0755);
    snprintf(path, sizeof path, "logs/%c.log", id[0]);
    if (!freopen(path, "a", stdout))
        return 1;
    setvbuf(stdout, NULL, _IOLBF, 0);
    kv_init(STRIPED);
    wal = calloc(MAXLOG, sizeof *wal);
    strcpy(wal[0].hash, "genesis");
    snprintf(path, sizeof path, "data/%c.wal", id[0]);
    walfd = open(path, O_RDWR | O_CREAT | O_APPEND, 0644);
    FILE *f = fopen(path, "r");
    char line[256];
    while (f && fgets(line, sizeof line, f)) {
        struct entry e;
        char want[65];
        long i;
        if (sscanf(line, "%ld %ld %32s %64s %64s", &i, &e.term, e.key, e.val, want) != 5 || i != last + 1)
            break;
        chain_hash(i, &e);
        if (strcmp(e.hash, want)) {
            say("WAL broken at entry %ld: hash does not match, dropping it and all later entries", i);
            break;
        }
        e.end = wal[last].end + strlen(line);
        wal[++last] = e;
    }
    if (f)
        fclose(f);
    if (ftruncate(walfd, wal[last].end))
        return 1;
    snprintf(path, sizeof path, "data/%c.state", id[0]);
    statefd = open(path, O_RDWR | O_CREAT, 0644);
    f = fdopen(dup(statefd), "r");
    if (fscanf(f, "%ld %d", &term, &voted) != 2)
        term = 0, voted = -1;
    fclose(f);
    say("start: port %d, %ld entries in WAL, term %ld, delta %d ms, dead after %d ms", port[0], last, term, DELTA, DEAD);

    int ls = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    struct sockaddr_in a = addr_of(0, 1);
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (bind(ls, (struct sockaddr *)&a, sizeof a) || listen(ls, 128)) {
        perror("node");
        return 1;
    }
    srand(getpid());
    heard[1] = heard[2] = leader_contact = now_ms();
    timeout_ms = DEAD + rand() % (2 * DELTA);
    pthread_t t;
    for (long p = 1; p < 3; p++)
        pthread_create(&t, NULL, peer_loop, (void *)p);
    pthread_create(&t, NULL, accept_loop, (void *)(long)ls);
    for (;;) {
        usleep(DELTA * 250);
        tick();
    }
}
