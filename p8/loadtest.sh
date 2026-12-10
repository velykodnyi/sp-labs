#!/bin/sh
V=$((64 * (1 << (2 * (4 % 3)))))
D=${D:-30}
mkdir -p ../../p8/out
make -s
ulimit -n 65536
head -c $V /dev/zero | tr '\0' v > /tmp/value.txt

run() {
    taskset -c 0-3 ./httpkv "$@" 60 2>/dev/null &
    S=$!
    sleep 0.5
    curl -s -X PUT --data-binary @/tmp/value.txt http://127.0.0.1:8088/key/bench
    taskset -c 4-7 wrk -t4 -c$n -d3s http://127.0.0.1:8088/key/bench > /dev/null
    (sleep 1; LC_ALL=C pidstat -u -r -w -t -p $S 1 $((D - 2)) > /tmp/pidstat.txt) &
    taskset -c 4-7 wrk -t4 -c$n -d${D}s --latency http://127.0.0.1:8088/key/bench > ../../p8/out/wrk_$1$2_$n.txt
    wait $!
    printf '%-8s N=%-5s %s p50=%s p99=%s ' "$1$2" $n "$(grep Requests/sec ../../p8/out/wrk_$1$2_$n.txt)" \
        "$(awk '/ 50%/ {print $2}' ../../p8/out/wrk_$1$2_$n.txt)" "$(awk '/ 99%/ {print $2}' ../../p8/out/wrk_$1$2_$n.txt)"
    awk '/^Average/ && /%CPU/ {s = 1} /^Average/ && /RSS/ {s = 2} /^Average/ && /cswch/ {s = 3}
         /^Average/ && $4 == "-" && s == 1 {cpu = $9} /^Average/ && $4 == "-" && s == 2 {rss = $8}
         /^Average/ && $3 == "-" && s == 3 {cs += $5 + $6}
         END {printf "CPU=%s%% RSS=%.0fMiB cswch/s=%.0f\n", cpu, rss / 1024, cs}' /tmp/pidstat.txt
    if [ "$1$2$n" = epoll15000 ]; then
        taskset -c 4-7 wrk -t4 -c$n -d15s http://127.0.0.1:8088/key/bench > /dev/null &
        sleep 3
        sudo timeout -s INT 5 strace -c -f -p $S > ../../p8/out/strace_c.txt 2>&1
        sleep 7 | sudo timeout -s INT 6 perf top -p $S -e cpu-clock --stdio -d 5 -E 15 --no-children > ../../p8/out/perf_top.txt 2>/dev/null
        wait $!
    fi
    kill -TERM $S
    wait $S
}

for mode in "threads 0" "epoll 1" "epoll 4"; do
    for n in 100 1000 5000; do run $mode; done
done | tee ../../p8/out/table83.txt
