#!/bin/sh
F=/tmp/cluster.fifo
cd "$(dirname "$0")"
make -s
case $1 in
start)
    [ "$2" = clean ] && rm -rf data logs
    mkdir -p logs
    ../p3/procman $F >> logs/procman.log &
    until [ -p $F ]; do sleep 0.1; done
    echo "start ./node --id A --port 9001 --peers B=9002,C=9003" > $F
    echo "start ./node --id B --port 9002 --peers A=9001,C=9003" > $F
    echo "start ./node --id C --port 9003 --peers A=9001,B=9002" > $F
    sleep 2
    "$0" status ;;
stop)
    pkill -TERM -x procman
    sleep 1 ;;
status)
    for i in 1 2 3; do curl -s -m 1 http://127.0.0.1$i:900$i/status || echo "node $i: no answer"; done ;;
esac
