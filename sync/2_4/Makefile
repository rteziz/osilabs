CC = cc
CFLAGS = -O2 -g -std=c11 -Wall -Wextra -Werror

.PHONY: all check clean
all: locks-demo
locks-demo: main.c locks.c locks.h
	$(CC) $(CFLAGS) main.c locks.c -pthread -o $@
check: locks-demo
	sh check.sh
clean:
	rm -f locks-demo
