CFLAGS = -O2 -Wall -pthread
KV = ../p5

all: kvserver kvlat

kvserver: kvserver.c $(KV)/kv.c
	$(CC) $(CFLAGS) -I$(KV) $^ -o $@

clean:
	rm -f kvserver kvlat
