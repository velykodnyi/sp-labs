#!/bin/sh
F=/tmp/pm.fifo
W=$(pwd)/worker
make -s
mkdir -p ../../p3/out
rm -f $F
cmd() { echo ">>> $*"; echo "$*" > $F; sleep 0.5; }
wait_fifo() { until [ -p $F ]; do sleep 0.1; done; }

./procman $F > ../../p3/out/procman.log &
PM=$!
wait_fifo
cmd start $W
cmd start $W 500
cmd start $W 5000
cmd start /no/such/program
cmd list
pstree -p $PM
cmd stop
cmd stop abc
cmd stop 99
cmd "   stop    99  "
cmd frobnicate 1 2
head -c 3000 /dev/zero | tr '\0' A > $F; echo > $F
cmd stop 2
cmd stop 3
sleep 3
cmd restart 1
cmd list
for i in 1 2 3 4 5; do echo "start $W 0 0" > $F; done
sleep 1
ps -eo pid,ppid,stat,comm | awk 'NR == 1 || $3 ~ /^Z/'
ps -o pid,ppid,stat,cmd --ppid $PM
kill -KILL $PM
sleep 0.5
ps -o pid,ppid,stat,cmd -C worker
pkill -x worker
rm -f $F

./procman $F >> ../../p3/out/procman.log &
PM=$!
wait_fifo
cmd start $W
cmd start $W 300
kill -TERM $PM
wait $PM
echo "workers left: $(pgrep -xc worker)"
cat ../../p3/out/procman.log

rm -f $F
strace -f -e trace=clone,execve,wait4 -o ../../p3/out/strace.txt ./procman $F > /dev/null &
wait_fifo
cmd start $W 0 0
pkill -TERM -x procman
wait
grep -E 'clone|execve|wait4' ../../p3/out/strace.txt

for i in 1 2 3 4 5; do taskset -c 2,4 ./ipcbench; done | tee ../../p3/out/ipcbench.txt
for i in 1 2 3; do taskset -c 2 ./ipcbench; done | tee ../../p3/out/ipcbench_1cpu.txt
