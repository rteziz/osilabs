CC = gcc
CFLAGS = -O2 -g -Wall -Wextra -Werror -std=c11

all: list-threads

list-threads: main.c storage.c storage.h
	$(CC) $(CFLAGS) main.c storage.c -pthread -o $@

clean:
	rm -f list-threads list-asan list-tsan

.PHONY: all clean
