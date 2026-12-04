#!/bin/sh
N=10000
make -s
mkdir -p ../../p4/out
./test_alloc
valgrind ./test_alloc 20000 2>&1 | tee ../../p4/out/valgrind.txt | grep -E 'passed|ERROR SUMMARY|in use at exit'
for a in my libc; do
    strace -e trace=mmap,munmap,brk,write -o ../../p4/out/strace_$a.txt ./bench $a $N > /dev/null 2>&1
    echo "$a: $(sed -n '/@@start/,/@@end/p' ../../p4/out/strace_$a.txt | grep -cE '^(mmap|munmap|brk)') mmap/munmap/brk"
    ./bench $a $N maps | tee ../../p4/out/pmap_$a.txt
done
for a in my libc; do for i in 1 2 3 4 5; do ./bench $a $N; done; done | tee ../../p4/out/latency.txt
for m in "seq x" seq "chase x" chase; do
    echo "== traverse $m"
    sudo perf stat -r 5 -e cache-misses,cache-references,dTLB-load-misses ./traverse $m 2>&1 |
        grep -E 'ns/node|cache|TLB|elapsed'
done | tee ../../p4/out/perf.txt
