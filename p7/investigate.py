import os, signal, socket, subprocess, time

PORT, T = 7000, 10
os.makedirs("../../p7/out", exist_ok=True)
srv = None


def start():
    global srv
    srv = subprocess.Popen(["./kvserver", str(PORT), "/tmp/kv7.data"], stderr=open("../../p7/out/server.log", "a"))
    time.sleep(0.3)


def connect():
    return socket.create_connection(("127.0.0.1", PORT), timeout=T + 5)


def capture(name, action):
    dump = subprocess.Popen(["tcpdump", "-i", "lo", "-n", "-l", f"tcp port {PORT}"],
                            stdout=open(f"../../p7/out/tcpdump_{name}.txt", "w"), stderr=subprocess.DEVNULL)
    trace = None
    if srv.poll() is None:
        tids = sum((["-p", t] for t in os.listdir(f"/proc/{srv.pid}/task")), [])
        trace = subprocess.Popen(["strace", "-f", "-e", "trace=accept,recvfrom,sendto,shutdown,close",
                                  "-o", f"../../p7/out/strace_{name}.txt"] + tids, stderr=subprocess.DEVNULL)
    time.sleep(0.5)
    result = action()
    time.sleep(0.4)
    ss = subprocess.run(["ss", "-tan", f"( sport = :{PORT} or dport = :{PORT} )"],
                        capture_output=True, text=True).stdout
    for p in (dump, trace):
        if p:
            p.send_signal(signal.SIGINT)
            p.wait()
    print(f"\n===== {name}: {result}")
    print(open(f"../../p7/out/tcpdump_{name}.txt").read().strip())
    print(ss.strip())
    if trace:
        print(open(f"../../p7/out/strace_{name}.txt").read().strip())


def alive():
    try:
        with connect() as s:
            s.sendall(b"PUT probe 1\n")
            return s.recv(100).decode().strip()
    except OSError as e:
        return f"DEAD ({e})"


def exchange(*chunks, rst=False):
    s = connect()
    for c in chunks:
        s.sendall(c)
        time.sleep(0.3)
    s.settimeout(1)
    out = b""
    try:
        while not rst and out.count(b"\n") < 3:
            d = s.recv(65536)
            if not d:
                break
            out += d
    except socket.timeout:
        pass
    if rst:
        s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, b"\1\0\0\0\0\0\0\0")
    s.close()
    return out.decode(errors="replace").strip().replace("\n", " | ")[:80]


subprocess.run(["make", "-s"], check=True)
start()
c = {}
capture("connect", lambda: c.setdefault("s", connect()) and "connected")
def request():
    c["s"].sendall(b"PUT a 1\nGET a\n")
    out = b""
    while out.count(b"\n") < 2:
        out += c["s"].recv(100)
    return out


capture("request", request)
capture("client_close", lambda: c["s"].close() or "client close()")
capture("idle", lambda: c.setdefault("i", connect()) and time.sleep(T + 1) or c["i"].recv(100))
c["i"].close()


def sigterm():
    s = connect()
    s.sendall(b"GET a\n")
    s.recv(100)
    srv.send_signal(signal.SIGTERM)
    srv.wait()
    return f"exit code {srv.returncode}, client recv {s.recv(100)!r}"


capture("sigterm", sigterm)


def refused():
    try:
        connect()
    except OSError as e:
        return str(e)


capture("refused", refused)
start()
print("\n===== bad input")
cases = [("parts", lambda: exchange(b"PU", b"T a 1\nGE", b"T a\n")),
         ("two together", lambda: exchange(b"PUT b 2\nGET b\n")),
         ("GET no key", lambda: exchange(b"GET\n")),
         ("GET a b c d", lambda: exchange(b"GET a b c d\n")),
         ("2000 random", lambda: exchange(os.urandom(2000) + b"\n")),
         ("value 5000 B", lambda: exchange(b"PUT big " + b"x" * 5000 + b"\n"))]
for name, fn in cases:
    print(f"{name:14} -> {fn():80} | alive: {alive()}")
exchange(b"PUT big " + b"y" * 4096 + b"\n")
exchange(b"GET big\n" * 20000, rst=True)
time.sleep(0.3)
print(f"{'RST mid-reply':14} -> {open('../../p7/out/server.log').read().splitlines()[-1]} | alive: {alive()}")
capture("partial", lambda: exchange(b"PU", b"T p 1\n"))
for mode in ["", "s", "sn"]:
    print(subprocess.run(["./kvlat", "1000", mode], capture_output=True, text=True).stdout.strip())
capture("split", lambda: subprocess.run(["./kvlat", "3", "s"], capture_output=True, text=True).stdout.strip())
print(subprocess.run("(printf 'PUT x 1\\n'; sleep 1; printf 'GET x\\n') | nc -N 127.0.0.1 7000 & sleep 0.3; "
                     "printf 'GET x\\n' | nc -N 127.0.0.1 7000; wait; echo PING | nc -u -w1 127.0.0.1 7000",
                     shell=True, capture_output=True, text=True).stdout)
srv.send_signal(signal.SIGTERM)
srv.wait()
