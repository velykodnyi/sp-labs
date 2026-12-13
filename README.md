# System programming labs

Each practice is a separate folder with C sources and a `Makefile`. Practices 6–9 reuse the key-value store from `p5/kv.c`, and practice 9 also uses the supervisor from `p3`.

## How to run

Linux with gcc and make is required (tested on Ubuntu 26.04, kernel 7.0, x86-64). Run from the practice's folder:

```
cd p1
make
./run.sh
```

The scripts save their output to `../../pN/out/`.

## Practice 1 — a program through the eyes of the OS — `p1`

`./run.sh` builds `argstat` three ways (`printf`, `write`, `syscall`) and examines it with strace, ltrace, readelf, objdump and GDB (`gdb.txt`).

## Practice 3 — process supervisor — `p3`

`./run.sh` starts `procman`, sends it commands through a FIFO (`start`, `list`, `stop`, `restart`) and compares a pipe with a POSIX message queue (`ipcbench`).

## Practice 4 — memory allocator — `p4`

`./run.sh` tests `my_malloc` / `my_free` (built on `mmap`) under valgrind, compares them with glibc and measures cache locality with `perf` (`traverse`).

## Practice 5 — concurrent key-value store — `p5`

`./run.sh` runs the store without locks, with one mutex and with 64 striped mutexes, under ThreadSanitizer, and shows a deadlock and its fix. `figures/plot.py` draws the speedup chart.

## Practice 6 — mini sandbox — `p6`

`sudo ./run.sh` prepares an Alpine root (`setup_rootfs.sh`) and runs `sandbox`: new PID, UTS, mount and network namespaces, `pivot_root` and cgroup v2 limits.

## Practice 7 — network key-value service — `p7`

`sudo python3 investigate.py` runs `kvserver` (TCP and UDP) and checks the TCP connection life cycle, bad clients and the Nagle delay (`kvlat`).

## Practice 8 — high-performance server — `p8`

`./functional.sh` and `./loadtest.sh` test `httpkv` in two modes: a thread per connection and an epoll loop.

## Practice 9 — fault-tolerant node — `p9`

`./cluster.sh start` starts three nodes with leader election and a hash-chained log; `sudo python3 chaos.py` kills nodes and breaks the network between them.
