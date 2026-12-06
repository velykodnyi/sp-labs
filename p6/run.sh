#!/bin/sh
R=/srv/rootfs
Q=$((20 * (1 + 4 % 3)))
WORK="kvfill 10000 1 300 /data/store.kv"
make -s && ./setup_rootfs.sh $R
mkdir -p ../../p6/out

{
for args in "-m abc $R true" "-c 5000 $R true" "/no/such/dir true" "$R /no/such/cmd" "$R sh -c 'exit 7'"; do
    echo "\$ sandbox $args"
    eval ./sandbox $args 2>&1 | grep -v usage_usec
done
echo "\$ sandbox $R sleep 100, then kill -9 <host pid of sleep>"
./sandbox $R sleep 100 2>&1 | grep -v usage_usec &
sleep 0.5
pkill -KILL -x sleep -P $(pgrep -x sandbox)
wait
echo "cgroups left: $(ls /sys/fs/cgroup | grep -c sandbox), mounts left: $(grep -c $R /proc/mounts)"
} | tee ../../p6/out/errors.txt
strace -f -e trace=clone,pivot_root,mount,write,sethostname -o ../../p6/out/strace.txt ./sandbox -m 64 $R true
grep -E 'clone\(|pivot_root|cgroup|"[0-9]+", |sethostname|proc' ../../p6/out/strace.txt

./sandbox $R sh -c "$WORK & sleep 100; :" 2>/dev/null &
docker run -d --rm --name ref alpine sleep 600 >/dev/null
sleep 1
for p in 1 $(pgrep -P $!) $(docker inspect -f '{{.State.Pid}}' ref); do
    echo "== host pid $p: $(grep NSpid /proc/$p/status)"
    echo "processes: $(nsenter -t $p -p -m ps -e | tail -n +2 | grep -vcw ps)"
    echo "interfaces: $(nsenter -t $p -n ip -br link | awk '{print $1, $2}' | tr '\n' ' ')"
    echo "new namespaces: $(for t in pid mnt net uts ipc user cgroup; do [ $(readlink /proc/$p/ns/$t) != $(readlink /proc/1/ns/$t) ] && echo -n "$t "; done)"
    echo "cgroup: $(cat /proc/$p/cgroup)"
done | tee ../../p6/out/isolation.txt
nsenter -t $(pgrep -P $!) -a sh -c 'hostname; ps; ls -l /data' | tee -a ../../p6/out/isolation.txt
pkill -KILL -P $!
docker rm -f ref >/dev/null

./sandbox_noproc $R sh -c 'ps; ls /proc' | tee ../../p6/out/noproc.txt
unshare --pid --fork sh -c 'echo "pid $$"; ps -e | head -3; ps -e | wc -l' | tee -a ../../p6/out/noproc.txt
./sandbox $R sh -c 'sleep 601 & ps; :' | tee ../../p6/out/pid1.txt
sleep 0.5
echo "host, after the first shell exited: $(ps -eo pid,args | awk '$2 == "sleep" && $3 == 601' | grep . || echo 'no sleep 601')" | tee -a ../../p6/out/pid1.txt

{
echo "no limits:"; ./sandbox $R $WORK
echo "Q = $Q%:"; ./sandbox -c $Q $R $WORK
passes() { for i in 1 2 3; do ./sandbox -m $1 $R $WORK >/dev/null 2>&1 || return 1; done; }
m=32
while passes $m; do m=$((m - 1)); done
echo "M_min = $((m + 1)) MiB:"; ./sandbox -m $((m + 1)) $R $WORK
echo "below, $m MiB:"
for i in 1 2 3 4 5 6 7 8 9 10; do out=$(./sandbox -m $m $R $WORK 2>&1) || break; done
echo "$out"
} 2>&1 | tee ../../p6/out/limits.txt
