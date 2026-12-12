CFLAGS = -O2 -g -Wall -pthread
KV = ../p5

all: node
	$(MAKE) -C ../p3 procman

node: node.c $(KV)/kv.c
	$(CC) $(CFLAGS) -I$(KV) $^ -o $@

clean:
	rm -f node
