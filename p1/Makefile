CFLAGS = -O0 -g -Wall

all: argstat_printf argstat_write argstat_syscall

argstat_printf: argstat.c
	$(CC) $(CFLAGS) -DUSE_PRINTF $< -o $@
argstat_write: argstat.c
	$(CC) $(CFLAGS) $< -o $@
argstat_syscall: argstat.c
	$(CC) $(CFLAGS) -DUSE_SYSCALL $< -o $@

clean:
	rm -f argstat_printf argstat_write argstat_syscall
