import os, re, signal, subprocess, sys, threading, time, urllib.error, urllib.request

DEAD = 1000
NODES = {"A": 1, "B": 2, "C": 3}
FIFO = "/tmp/cluster.fifo"
cuts = []


def sh(cmd):
    return subprocess.run(cmd, shell=True, capture_output=True, text=True).stdout


def ms():
    return time.monotonic() * 1000


def http(method, n, path, data=None, timeout=0.5):
    i = NODES[n]
    req = urllib.request.Request(f"http://127.0.0.1{i}:900{i}{path}", data=data, method=method)
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.status, r.read().decode()
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode()
    except OSError:
        return None, ""


def status(n, timeout=0.5):
    code, body = http("GET", n, "/status", timeout=timeout)
    return body.split() if code == 200 else None


def leader():
    for _ in range(100):
        ls = [n for n in NODES if (s := status(n)) and s[1] == "leader"]
        if len(ls) == 1:
            return ls[0]
        time.sleep(0.1)


def procman(cmd):
    with open(FIFO, "w") as f:
        f.write(cmd + "\n")
    time.sleep(0.3)


def events(since, pattern, node=None):
    out = []
    for n in NODES:
        for line in open(f"logs/{n}.log"):
            m = re.match(r"\[(\d+)\] (\w) (.*)", line)
            if m and int(m[1]) >= since and re.search(pattern, m[3]) and node in (None, n):
                out.append((int(m[1]), n, m[3]))
    return sorted(out)


class Writer(threading.Thread):
    def __init__(self, prefix):
        super().__init__(daemon=True)
        self.prefix, self.ok, self.fails, self.stop = prefix, [], [], False

    def run(self):
        i, target = 0, leader() or "A"
        while not self.stop:
            i += 1
            code, body = http("PUT", target, f"/key/{self.prefix}{i}", f"v{i}".encode(), timeout=2.5)
            time.sleep(0.02)
            if code == 200:
                self.ok.append((ms(), f"{self.prefix}{i}"))
            else:
                self.fails.append(ms())
                m = re.search(r"leader (\w) at", body)
                target = m[1] if m else next(n for n in NODES if n != target)
                time.sleep(0.05)


def converged():
    for _ in range(50):
        s = [status(n) for n in NODES]
        if all(s) and len({(x[7], x[11]) for x in s}) == 1:
            return f"all at commit {s[0][7]}, hash {s[0][11]}"
        time.sleep(0.2)
    return "DIVERGED: " + "; ".join(" ".join(x or ["?"]) for x in s)


def lost(w):
    return sum(http("GET", n, f"/key/{k}")[0] != 200 for _, k in w.ok for n in NODES)


def table93():
    print(f"### Table 9.3 (DELTA {DEAD // 5} ms, dead after {DEAD} ms)")
    w = Writer("a")
    w.start()
    time.sleep(2)
    L = leader()
    pid = int(status(L)[13])
    t0 = ms()
    os.kill(pid, signal.SIGKILL)
    time.sleep(4)
    t_restart = ms()
    procman(f"restart {NODES[L]}")
    time.sleep(3)
    w.stop = True
    w.join()
    rows = [("kill -9 leader " + L, t0, "")]
    for name, pat, node in [("suspect", f"suspect {L}", None), ("declared dead", f"{L} declared dead", None),
                            ("new leader", "leader for term", None), ("first write", "committed", None)]:
        e = next(x for x in events(t0, pat) if x[1] != L)
        rows.append((name, e[0], f"{e[1]}: {e[2]}"))
    rows.append(("restart " + L, t_restart, ""))
    e = next(x for x in events(t_restart, "caught up", L))
    rows.append(("caught up", e[0], f"{e[1]}: {e[2]}"))
    for name, t, line in rows:
        print(f"{name:16} {t - t0:7.0f} ms  {line}")
    print(converged())
    print(f"confirmed writes {len(w.ok)}, failed attempts {len(w.fails)}, missing reads {lost(w)} of {3 * len(w.ok)}")


def scenario(name, inject, heal, seconds=5):
    w = Writer(re.sub(r"\W", "", name))
    w.start()
    time.sleep(1)
    t0 = ms()
    believed = {n: s[1] for n in NODES if (s := status(n))}
    info = inject() or ""
    most = 0
    while ms() < t0 + seconds * 1000:
        for n in NODES:
            s = status(n, timeout=0.3)
            if s:
                believed[n] = s[1]
        most = max(most, list(believed.values()).count("leader"))
        time.sleep(0.2)
    heal()
    t1 = ms()
    time.sleep(4)
    w.stop = True
    w.join()
    ok = sum(t0 < t <= t1 for t, _ in w.ok)
    failed = sum(t0 < t <= t1 for t in w.fails)
    print(f"{name:18} writes during fault: {ok} ok, {failed} failed; leaders at once: {most}; "
          f"{converged()}; confirmed lost: {lost(w)} {info}")
    return t0


def cut(n):
    ip = f"127.0.0.1{NODES[n]}"
    for rule in (f"-s {ip} -j DROP", f"-d {ip} -j DROP"):
        sh(f"iptables -I INPUT {rule}")
        cuts.append(rule)


def uncut():
    while cuts:
        sh(f"iptables -D INPUT {cuts.pop()}")


def tamper(n):
    path = f"data/{n}.wal"
    lines = open(path).read().splitlines(keepends=True)
    i = len(lines) // 2
    pos = sum(map(len, lines[:i])) + len(" ".join(lines[i].split()[:3])) + 2
    with open(path, "r+b") as f:
        f.seek(pos)
        old = f.read(1)
        f.seek(pos)
        f.write(b"X" if old != b"X" else b"Y")
    return f"(follower {n}: entry {i + 1} of {len(lines)}, byte {old.decode()!r} changed)"


def table94():
    print(f"\n### Table 9.4")
    tc = lambda q: lambda: sh(f"tc qdisc add dev lo root netem {q}")
    untc = lambda: sh("tc qdisc del dev lo root")
    scenario(f"delay {DEAD} ms", tc(f"delay {DEAD}ms"), untc)
    scenario("loss 30%", tc("loss 30%"), untc)
    L = leader()
    scenario("no follower", lambda: cut(next(n for n in NODES if n != L)), uncut)
    L = leader()
    scenario("no leader", lambda: cut(L), uncut)
    L = leader()
    pid = int(status(L)[13])
    t = scenario("leader STOP/CONT", lambda: os.kill(pid, signal.SIGSTOP), lambda: os.kill(pid, signal.SIGCONT), 3)
    for e in events(t, "step down|leader for term|following|declared dead"):
        print(f"   {e[0] - t:+6.0f} ms {e[1]}: {e[2]}")
    F = next(n for n in NODES if n != leader())

    def tamper_follower():
        procman(f"stop {NODES[F]}")
        time.sleep(1)
        info = tamper(F)
        procman(f"restart {NODES[F]}")
        return info

    t = scenario("WAL tampering", tamper_follower, lambda: None, 3)
    for e in events(t, "WAL|dropping|caught up|start", F):
        print(f"   {e[0] - t:+6.0f} ms {e[1]}: {e[2]}")


try:
    subprocess.run(["./cluster.sh", "start", "clean"], check=True)
    if sys.argv[1:] in ([], ["table93"]):
        table93()
    if sys.argv[1:] in ([], ["table94"]):
        table94()
finally:
    sh("tc qdisc del dev lo root")
    uncut()
    sh("./cluster.sh stop")
