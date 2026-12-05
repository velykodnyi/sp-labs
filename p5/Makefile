CFLAGS = -O2 -g -Wall -pthread

all: kvtest kvtest_tsan deadlock deadlock_fixed

kvtest: kvtest.c kv.c kv.h
	$(CC) $(CFLAGS) kvtest.c kv.c -o $@
kvtest_tsan: kvtest.c kv.c kv.h
	$(CC) $(CFLAGS) -O1 -fsanitize=thread kvtest.c kv.c -o $@
deadlock: deadlock.c kv.c kv.h
	$(CC) $(CFLAGS) -O0 -DDEADLOCK deadlock.c kv.c -o $@
deadlock_fixed: deadlock.c kv.c kv.h
	$(CC) $(CFLAGS) -O0 deadlock.c kv.c -o $@

clean:
	rm -f kvtest kvtest_tsan deadlock deadlock_fixed
