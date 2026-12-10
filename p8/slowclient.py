import socket, sys, time

pid = int(sys.argv[1])
req = b"GET /key/bench HTTP/1.1\r\n\r\n"


def rss():
    return next(l.split()[1] for l in open(f"/proc/{pid}/status") if l.startswith("VmRSS"))


def latency_ms(n=200):
    s = socket.create_connection(("127.0.0.1", 8088))
    t = time.perf_counter()
    for _ in range(n):
        s.sendall(req)
        buf = b""
        while b"\r\n\r\n" not in buf or len(buf.split(b"\r\n\r\n", 1)[1]) < int(buf.split(b"Content-Length: ")[1].split(b"\r")[0]):
            buf += s.recv(65536)
    return (time.perf_counter() - t) / n * 1000


print(f"before: RSS {rss()} KiB, other client {latency_ms():.3f} ms/request")
slow = socket.create_connection(("127.0.0.1", 8088))
slow.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
slow.setblocking(False)
sent, end = 0, time.time() + 5
while time.time() < end:
    try:
        sent += slow.send(req * 100) // len(req)
    except BlockingIOError:
        time.sleep(0.01)
print(f"slow client sent {sent} requests in 5 s and read nothing")
print(f"during: RSS {rss()} KiB, other client {latency_ms():.3f} ms/request")
