#!/bin/sh
set -e
R=${1:-/srv/rootfs}
A=$(uname -m)
mkdir -p "$R"
[ -x "$R/bin/busybox" ] || curl -fsSL "https://dl-cdn.alpinelinux.org/alpine/v3.20/releases/$A/alpine-minirootfs-3.20.3-$A.tar.gz" | tar -xz -C "$R"
mkdir -p "$R/data"
[ -c "$R/dev/null" ] || mknod -m 666 "$R/dev/null" c 1 3
cp kvfill "$R/bin/"
