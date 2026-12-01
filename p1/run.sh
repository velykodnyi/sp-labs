#!/bin/sh
set -e
make -s
mkdir -p ../../p1/out
A="2 3 4 5"
for v in printf write syscall; do
    ./argstat_$v $A
    ./argstat_$v 2 3 || echo "wrong count: exit $?"
    ./argstat_$v 2 x 4 5 || echo "not a number: exit $?"
    strace -o ../../p1/out/strace_$v.txt ./argstat_$v $A >/dev/null
    strace -c -o ../../p1/out/strace_c_$v.txt ./argstat_$v $A >/dev/null
    ltrace -o ../../p1/out/ltrace_$v.txt ./argstat_$v $A >/dev/null
done
B=./argstat_write
file $B
ldd $B
readelf -h $B | grep -E 'Class|Machine|Type|Entry'
readelf -S -W $B > ../../p1/out/sections.txt
readelf -s -W $B | grep -E ' (main|_start)$'
objdump -d --disassemble=main $B | grep -E "^ +[0-9a-f]+:" | sed "s/^ *//" > ../../p1/out/main.asm
gdb -q -batch -x gdb.txt --args $B $A > ../../p1/out/gdb.txt 2>&1
