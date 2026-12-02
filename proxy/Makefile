CC = cc
CFLAGS = -std=c11 -Wall -Wextra -Wpedantic -O2 -pthread

proxy: proxy.c
	$(CC) $(CFLAGS) proxy.c -o proxy

clean:
	rm -f proxy

.PHONY: clean
