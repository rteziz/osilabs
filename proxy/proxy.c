#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

#define HEADER_SIZE 16384
#define BLOCK_SIZE 8192

typedef struct Block {
    char data[BLOCK_SIZE];
    size_t size;
    struct Block *next;
} Block;

typedef struct Entry {
    char *key;
    char *host;
    char *port;
    char *request;
    Block *first, *last;
    int done, failed;
    pthread_mutex_t mutex;
    pthread_cond_t changed;
    struct Entry *next;
} Entry;

static Entry *cache;
static pthread_mutex_t cache_mutex = PTHREAD_MUTEX_INITIALIZER;

static int send_all(int fd, const char *data, size_t size) {
    while (size) {
        ssize_t n = send(fd, data, size, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        data += n;
        size -= (size_t)n;
    }
    return 0;
}

static void reply_error(int fd, const char *status) {
    char response[256];
    int n = snprintf(response, sizeof(response),
        "HTTP/1.0 %s\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", status);
    send_all(fd, response, (size_t)n);
}

static int connect_origin(const char *host, const char *port) {
    struct addrinfo hints = {0}, *addresses, *a;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &addresses)) return -1;
    int fd = -1;
    for (a = addresses; a; a = a->ai_next) {
        fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) continue;
        if (connect(fd, a->ai_addr, a->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(addresses);
    return fd;
}

static void *download(void *arg) {
    Entry *entry = arg;
    int failed = 0;
    int fd = connect_origin(entry->host, entry->port);
    if (fd < 0 || send_all(fd, entry->request, strlen(entry->request))) {
        failed = 1;
    } else {
        for (;;) {
            Block *block = malloc(sizeof(*block));
            if (!block) { failed = 1; break; }
            ssize_t n;
            do { n = recv(fd, block->data, sizeof(block->data), 0); }
            while (n < 0 && errno == EINTR);
            if (n <= 0) {
                free(block);
                if (n < 0) failed = 1;
                break;
            }
            block->size = (size_t)n;
            block->next = NULL;
            pthread_mutex_lock(&entry->mutex);
            if (entry->last) entry->last->next = block;
            else entry->first = block;
            entry->last = block;
            pthread_cond_broadcast(&entry->changed);
            pthread_mutex_unlock(&entry->mutex);
        }
    }
    if (fd >= 0) close(fd);
    pthread_mutex_lock(&entry->mutex);
    entry->failed = failed || !entry->first;
    entry->done = 1;
    pthread_cond_broadcast(&entry->changed);
    pthread_mutex_unlock(&entry->mutex);
    return NULL;
}

static void free_entry(Entry *e) {
    free(e->key); free(e->host); free(e->port); free(e->request);
    free(e);
}

static Entry *get_entry(const char *request, const char *host, const char *port) {
    pthread_mutex_lock(&cache_mutex);
    for (Entry *e = cache; e; e = e->next) {
        pthread_mutex_lock(&e->mutex);
        int usable = !e->failed;
        pthread_mutex_unlock(&e->mutex);
        if (usable && strcmp(e->key, request) == 0) {
            pthread_mutex_unlock(&cache_mutex);
            return e;
        }
    }
    Entry *e = calloc(1, sizeof(*e));
    if (!e) goto error;
    e->key = strdup(request);
    e->request = strdup(request);
    e->host = strdup(host);
    e->port = strdup(port);
    if (!e->key || !e->request || !e->host || !e->port) {
        free_entry(e); goto error;
    }
    if (pthread_mutex_init(&e->mutex, NULL)) { free_entry(e); goto error; }
    if (pthread_cond_init(&e->changed, NULL)) {
        pthread_mutex_destroy(&e->mutex); free_entry(e); goto error;
    }
    pthread_t thread;
    if (pthread_create(&thread, NULL, download, e)) {
        pthread_cond_destroy(&e->changed);
        pthread_mutex_destroy(&e->mutex);
        free_entry(e); goto error;
    }
    pthread_detach(thread);
    e->next = cache;
    cache = e;
    pthread_mutex_unlock(&cache_mutex);
    return e;
error:
    pthread_mutex_unlock(&cache_mutex);
    return NULL;
}

static void *serve_client(void *arg) {
    int fd = *(int *)arg;
    free(arg);
    char input[HEADER_SIZE], method[16], url[8192], version[16];
    size_t used = 0;
    input[0] = '\0';
    while (!strstr(input, "\r\n\r\n")) {
        if (used == sizeof(input) - 1) {
            reply_error(fd, "431 Request Header Fields Too Large"); goto out;
        }
        ssize_t n = recv(fd, input + used, sizeof(input) - 1 - used, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) goto out;
        used += (size_t)n;
        input[used] = '\0';
    }
    if (sscanf(input, "%15s %8191s %15s", method, url, version) != 3) {
        reply_error(fd, "400 Bad Request"); goto out;
    }
    if (strcmp(method, "GET")) {
        reply_error(fd, "501 Not Implemented"); goto out;
    }
    if ((strcmp(version, "HTTP/1.0") && strcmp(version, "HTTP/1.1")) ||
        strncmp(url, "http://", 7) || strpbrk(url, "\r\n#")) {
        reply_error(fd, "400 Bad Request"); goto out;
    }
    char host[1024], port[6] = "80", authority[1100];
    char *start = url + 7;
    size_t len = strcspn(start, "/?");
    if (!len || len >= sizeof(authority)) {
        reply_error(fd, "400 Bad Request"); goto out;
    }
    memcpy(authority, start, len); authority[len] = '\0';
    char *colon = strchr(authority, ':');
    if (colon) {
        *colon++ = '\0';
        char *end;
        long number = strtol(colon, &end, 10);
        if (!*colon || *end || number < 1 || number > 65535) {
            reply_error(fd, "400 Bad Request"); goto out;
        }
        snprintf(port, sizeof(port), "%ld", number);
    }
    if (!*authority || strlen(authority) >= sizeof(host) ||
        strpbrk(authority, "@[] \\")) {
        reply_error(fd, "400 Bad Request"); goto out;
    }
    strcpy(host, authority);
    char request[HEADER_SIZE];
    const char *path = start + len;
    snprintf(request, sizeof(request),
        "GET %s%s HTTP/1.0\r\nHost: %s:%s\r\nConnection: close\r\n\r\n",
        *path == '/' ? "" : "/", path, host, port);
    Entry *entry = get_entry(request, host, port);
    if (!entry) { reply_error(fd, "503 Service Unavailable"); goto out; }
    Block *previous = NULL;
    for (;;) {
        pthread_mutex_lock(&entry->mutex);
        Block *block;
        while (!(block = previous ? previous->next : entry->first) && !entry->done)
            pthread_cond_wait(&entry->changed, &entry->mutex);
        int failed = entry->failed;
        pthread_mutex_unlock(&entry->mutex);
        if (!block) {
            if (!previous && failed) reply_error(fd, "502 Bad Gateway");
            break;
        }
        if (send_all(fd, block->data, block->size)) break;
        previous = block;
    }
out:
    close(fd);
    return NULL;
}

int main(int argc, char **argv) {
    long port = 80;
    if (argc > 2) { fprintf(stderr, "Usage: %s [port]\n", argv[0]); return 1; }
    if (argc == 2) {
        char *end;
        port = strtol(argv[1], &end, 10);
        if (!*argv[1] || *end || port < 1 || port > 65535) {
            fprintf(stderr, "Invalid port\n"); return 1;
        }
    }
    signal(SIGPIPE, SIG_IGN);
    int server = socket(AF_INET, SOCK_STREAM, 0);
    if (server < 0) { perror("socket"); return 1; }
    int yes = 1;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    struct sockaddr_in address = {0};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons((unsigned short)port);
    if (bind(server, (struct sockaddr *)&address, sizeof(address)) || listen(server, 128)) {
        perror("bind/listen"); close(server); return 1;
    }
    printf("HTTP proxy listening on port %ld\n", port);
    for (;;) {
        int fd = accept(server, NULL, NULL);
        if (fd < 0) { if (errno != EINTR) perror("accept"); continue; }
        int *arg = malloc(sizeof(*arg));
        if (!arg) { close(fd); continue; }
        *arg = fd;
        pthread_t thread;
        if (pthread_create(&thread, NULL, serve_client, arg)) {
            free(arg); close(fd);
        } else pthread_detach(thread);
    }
}
