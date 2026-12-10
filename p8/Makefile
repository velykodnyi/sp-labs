CFLAGS = -O2 -g -Wall -pthread
KV = ../p5

httpkv: httpkv.c $(KV)/kv.c
	$(CC) $(CFLAGS) -I$(KV) $^ -o $@

clean:
	rm -f httpkv
