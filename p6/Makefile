CFLAGS = -O2 -Wall
KV = ../p5

all: sandbox sandbox_noproc kvfill

sandbox_noproc: sandbox.c
	$(CC) $(CFLAGS) -DNO_PROC $< -o $@
kvfill: kvfill.c $(KV)/kv.c
	$(CC) $(CFLAGS) -I$(KV) -pthread -static $^ -o $@

clean:
	rm -f sandbox sandbox_noproc kvfill
