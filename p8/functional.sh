#!/bin/sh
U=http://127.0.0.1:8088/key
./httpkv ${1:-epoll} 1 3 &
S=$!
sleep 0.3
c() { echo "$1 -> $(curl -s -o /dev/null -w '%{http_code}' "$@" | tail -c 3)"; }
c PUT -X PUT --data alice $U/user42
c GET $U/user42
c missing $U/nope
c POST -X POST --data x $U/user42
c path http://127.0.0.1:8088/
head -c 5000 /dev/zero | tr '\0' x > /tmp/big.txt
c "body 5000 B" -X PUT --data-binary @/tmp/big.txt $U/big
c "header 10 KiB" -H "X-Big: $(head -c 10000 /dev/zero | tr '\0' y)" $U/user42
c chunked -X PUT -H 'Transfer-Encoding: chunked' --data x $U/c
curl -si -X PUT --data-binary @/tmp/big.txt $U/big | tr -d '\r'
echo "keep-alive: $(curl -sv $U/user42 $U/user42 2>&1 | grep -c 'Re-using\|left intact')"
printf 'GET /key/user42 HTTP/1.1\r\n\r\nGET /key/nope HTTP/1.1\r\n\r\nGET /key/user42 HTTP/1.1\r\nConnection: close\r\n\r\n' |
    nc -q2 127.0.0.1 8088 | grep -ao 'HTTP/1.1 [0-9]*'
(printf 'GET /key/us'; sleep 0.3; printf 'er42 HTTP/1.1\r\nCo'; sleep 0.3; printf 'nnection: close\r\n\r\n') |
    nc -q2 127.0.0.1 8088 | head -1
(head -c 2000 /dev/urandom; printf '\r\n\r\n') | nc -q1 127.0.0.1 8088 | grep -ao 'HTTP/1.1 [0-9]*'
python3 -c "
import socket, time
s = socket.create_connection(('127.0.0.1', 8088)); t = time.time()
print('idle: recv', s.recv(10), 'after %.1f s' % (time.time() - t))"
kill -TERM $S
wait $S
