CC = gcc
CFLAGS = -O2 -g -Wall -Wextra -Werror -std=c11

all: queue-threads

queue-threads: queue.c queue-threads.c queue.h
	$(CC) $(CFLAGS) queue.c queue-threads.c -pthread -o $@

clean:
	rm -f queue-threads
