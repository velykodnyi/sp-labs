#!/bin/sh
make -s
mkdir -p ../../p5/out
for m in none global striped; do ./kvtest $m 8 2>&1 || echo "$m: exit code $?"; done | tee ../../p5/out/kvtest.txt
./kvtest_tsan none 4 2000 > ../../p5/out/tsan_none.txt 2>&1
grep -m1 -A12 'WARNING: ThreadSanitizer' ../../p5/out/tsan_none.txt
for m in global striped; do ./kvtest_tsan $m 4 2000 2>&1 | tee ../../p5/out/tsan_$m.txt; done
./deadlock &
sleep 1
sudo gdb -q -p $! -batch -ex 'thread apply all bt' 2>&1 | grep -E '^Thread|^#' | tee ../../p5/out/deadlock_gdb.txt
kill -9 $!
./deadlock_fixed | tee ../../p5/out/deadlock_fixed.txt
for m in global striped; do
    for t in 1 2 4 8 16; do ./kvtest $m $t bench; done
done | tee ../../p5/out/scaling.csv
for c in 0-7 0-3,8-11; do for i in 1 2 3; do echo "$c $(taskset -c $c ./kvtest striped 8 bench)"; done; done | tee ../../p5/out/ccd.txt
