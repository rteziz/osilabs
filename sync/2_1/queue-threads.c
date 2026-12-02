#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <string.h>
#include <errno.h>
#include <sys/types.h>
#include <unistd.h>

#include <limits.h>
#include <sched.h>

#include "queue.h"

#define RED "\033[41m"
#define NOCOLOR "\033[0m"

static int reader_cpu = 1;
static int writer_cpu = 1;
//124 таймер
//139 sigsegv
//134 sigabort
/*
current size 1000 | В момент чтения счётчика в очереди было 1000 элементов
attempts — первое число | Всего попыток добавить элемент
attempts — второе число | Всего попыток извлечь элемент
attempts — третье число | Попытки добавления минус попытки извлечения
counts — первое число  Успешные добавления
counts — второе число  Успешные извлечения
counts — третье число  Успешные добавления минус успешные извлечения
*/
void set_cpu(int n) {
	int err;
	cpu_set_t cpuset;
	pthread_t tid = pthread_self();

	CPU_ZERO(&cpuset);
	CPU_SET(n, &cpuset);

	err = pthread_setaffinity_np(tid, sizeof(cpu_set_t), &cpuset);
	if (err) {
		fprintf(stderr, "set_cpu(%d): %s\n", n, strerror(err));
		exit(EXIT_FAILURE);
	}

	printf("set_cpu: set cpu %d\n", n);
}

void *reader(void *arg) {
	int expected = 0;
	queue_t *q = (queue_t *)arg;
	printf("reader [%d %d %d]\n", getpid(), getppid(), gettid());

	set_cpu(reader_cpu);

	while (1) {
		int val = -1;
		int ok = queue_get(q, &val);
		if (!ok)
			continue;

		if (expected != val)
			printf(RED"ERROR: get value is %d but expected - %d" NOCOLOR "\n", val, expected);

		expected = val + 1;
	}

	return NULL;
}

void *writer(void *arg) {
	int i = 0;
	queue_t *q = (queue_t *)arg;
	printf("writer [%d %d %d]\n", getpid(), getppid(), gettid());

	set_cpu(writer_cpu);

	while (1) {
		int ok = queue_add(q, i);
		if (!ok)
			continue;
		i++;
	}

	return NULL;
}

static int number(const char *arg, int min, int max) {
	char *end;
	errno = 0;
	long value = strtol(arg, &end, 10);
	if (errno || end == arg || *end || value < min || value > max) {
		fprintf(stderr, "Invalid argument: %s\n", arg);
		exit(EXIT_FAILURE);
	}
	return (int)value;
}

int main(int argc, char **argv) {
	int capacity = 1000000;
	int yield = 1;
	if (argc == 5) {
		capacity = number(argv[1], 1, INT_MAX);
		reader_cpu = number(argv[2], 0, CPU_SETSIZE - 1);
		writer_cpu = number(argv[3], 0, CPU_SETSIZE - 1);
		yield = number(argv[4], 0, 1);
	} else if (argc != 1) {
		fprintf(stderr, "Usage: %s [capacity reader_cpu writer_cpu yield_0_or_1]\n", argv[0]);
		return EXIT_FAILURE;
	}
	setvbuf(stdout, NULL, _IOLBF, 0);
	pthread_t tid;
	queue_t *q;
	int err;

	printf("main [%d %d %d]\n", getpid(), getppid(), gettid());

	q = queue_init(capacity);

	err = pthread_create(&tid, NULL, reader, q);
	if (err) {
		printf("main: pthread_create() failed: %s\n", strerror(err));
		return -1;
	}

	if (yield)
		sched_yield();

	err = pthread_create(&tid, NULL, writer, q);
	if (err) {
		printf("main: pthread_create() failed: %s\n", strerror(err));
		return -1;
	}

	// TODO: join threads

	pthread_exit(NULL);

	return 0;
}
