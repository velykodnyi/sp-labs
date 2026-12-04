CFLAGS = -O2 -g -Wall

all: test_alloc bench traverse

test_alloc bench: %: %.c myalloc.c myalloc.h
	$(CC) $(CFLAGS) $@.c myalloc.c -o $@

clean:
	rm -f test_alloc bench traverse
