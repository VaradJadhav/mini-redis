/*
 * TCP server using select() for concurrent client handling.
 */

#include "../include/server.h"
#include "../include/db.h"
#include "../include/protocol.h"
#include "../include/aof.h"
#include "../include/expire.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <unistd.h>
#include <signal.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <strings.h>

#define MAX_CLIENTS 64
#define BUF_SIZE 4096
#define AOF_FILE "mini-redis.aof"

/* Global for signal handler */
static volatile sig_atomic_t g_running = 1;

static void sigint_handler(int sig) {
    (void)sig;
    g_running = 0;
}

/* Per-client state */
typedef struct {
    int fd;
    char buf[BUF_SIZE];
    size_t buf_len;
    int in_use;
} client_t;

/* Server context */
typedef struct {
    int listen_fd;
    db_t *db;
    aof_t *aof;
    client_t clients[MAX_CLIENTS];
} server_ctx_t;

/* AOF replay callback: apply SET/DEL to database */
static int aof_replay_callback(void *db_ctx, int argc, char **argv) {
    db_t *db = (db_t *)db_ctx;
    if (argc < 2) return 0;

    if (strcasecmp(argv[0], "SET") == 0 && argc == 3) {
        return db_set(db, argv[1], argv[2]) ? 0 : -1;
    }
    if (strcasecmp(argv[0], "DEL") == 0 && argc == 2) {
        db_del(db, argv[1]);
        return 0;
    }
    return 0;
}

/* AOF append wrapper for protocol layer */
static void aof_append_cb(void *ctx, const char *cmd) {
    server_ctx_t *ctx_s = (server_ctx_t *)ctx;
    if (ctx_s->aof) aof_append(ctx_s->aof, cmd);
}

/* Process full lines from client buffer, execute commands, send responses */
static void process_client(server_ctx_t *ctx, client_t *c) {
    while (c->buf_len > 0) {
        /* Find newline */
        char *nl = memchr(c->buf, '\n', c->buf_len);
        if (!nl) break;

        size_t line_len = (size_t)(nl - c->buf);
        char line[BUF_SIZE];
        if (line_len >= sizeof(line)) line_len = sizeof(line) - 1;
        memcpy(line, c->buf, line_len);
        line[line_len] = '\0';

        /* Remove from buffer */
        size_t consumed = line_len + 1;
        memmove(c->buf, c->buf + consumed, c->buf_len - consumed);
        c->buf_len -= consumed;

        /* Execute command */
        char out[BUF_SIZE];
        server_ctx_t *aof_ctx = ctx->aof ? ctx : NULL;
        size_t out_len = protocol_execute(line, line_len, out, sizeof(out),
                                          ctx->db, aof_ctx ? aof_append_cb : NULL,
                                          aof_ctx);

        if (out_len > 0) {
            ssize_t sent = send(c->fd, out, out_len, 0);
            if (sent <= 0) return;
        }
    }
}

int server_run(const char *host, int port) {
    server_ctx_t ctx = {0};

    /* Setup signal handler */
    struct sigaction sa = {0};
    sa.sa_handler = sigint_handler;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);

    /* Create database */
    ctx.db = db_create();
    if (!ctx.db) {
        fprintf(stderr, "Failed to create database\n");
        return -1;
    }

    /* Load AOF if exists */
    ctx.aof = aof_create(AOF_FILE);
    if (ctx.aof) {
        aof_replay(ctx.aof, ctx.db, aof_replay_callback);
    }

    /* Create listening socket */
    ctx.listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (ctx.listen_fd < 0) {
        perror("socket");
        db_destroy(ctx.db);
        if (ctx.aof) aof_destroy(ctx.aof);
        return -1;
    }

    int opt = 1;
    if (setsockopt(ctx.listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        perror("setsockopt");
        close(ctx.listen_fd);
        db_destroy(ctx.db);
        if (ctx.aof) aof_destroy(ctx.aof);
        return -1;
    }

    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    if (host && strlen(host) > 0) {
        if (inet_pton(AF_INET, host, &addr.sin_addr) <= 0) {
            fprintf(stderr, "Invalid host: %s\n", host);
            close(ctx.listen_fd);
            db_destroy(ctx.db);
            if (ctx.aof) aof_destroy(ctx.aof);
            return -1;
        }
    } else {
        addr.sin_addr.s_addr = INADDR_ANY;
    }

    if (bind(ctx.listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(ctx.listen_fd);
        db_destroy(ctx.db);
        if (ctx.aof) aof_destroy(ctx.aof);
        return -1;
    }

    if (listen(ctx.listen_fd, 32) < 0) {
        perror("listen");
        close(ctx.listen_fd);
        db_destroy(ctx.db);
        if (ctx.aof) aof_destroy(ctx.aof);
        return -1;
    }

    printf("mini-redis listening on %s:%d\n", host && host[0] ? host : "0.0.0.0", port);

    /* Main select loop */
    while (g_running) {
        fd_set read_fds;
        FD_ZERO(&read_fds);
        FD_SET(ctx.listen_fd, &read_fds);

        int max_fd = ctx.listen_fd;

        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (ctx.clients[i].in_use) {
                FD_SET(ctx.clients[i].fd, &read_fds);
                if (ctx.clients[i].fd > max_fd) max_fd = ctx.clients[i].fd;
            }
        }

        struct timeval tv = {.tv_sec = 1, .tv_usec = 0};
        int n = select(max_fd + 1, &read_fds, NULL, NULL, &tv);
        if (n < 0) {
            if (errno == EINTR) continue;
            perror("select");
            break;
        }
        if (n == 0) {
            /* Timeout - evict expired keys periodically */
            expire_evict(ctx.db);
            continue;
        }

        /* New connection */
        if (FD_ISSET(ctx.listen_fd, &read_fds)) {
            int client_fd = accept(ctx.listen_fd, NULL, NULL);
            if (client_fd >= 0) {
                int slot = -1;
                for (int i = 0; i < MAX_CLIENTS; i++) {
                    if (!ctx.clients[i].in_use) { slot = i; break; }
                }
                if (slot >= 0) {
                    ctx.clients[slot].fd = client_fd;
                    ctx.clients[slot].buf_len = 0;
                    ctx.clients[slot].in_use = 1;
                } else {
                    close(client_fd);
                }
            }
        }

        /* Client data */
        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (!ctx.clients[i].in_use) continue;
            if (!FD_ISSET(ctx.clients[i].fd, &read_fds)) continue;

            client_t *c = &ctx.clients[i];
            ssize_t nread = recv(c->fd, c->buf + c->buf_len, BUF_SIZE - c->buf_len - 1, 0);

            if (nread <= 0) {
                close(c->fd);
                c->in_use = 0;
                continue;
            }

            c->buf_len += (size_t)nread;
            c->buf[c->buf_len] = '\0';

            if (c->buf_len >= BUF_SIZE - 1) {
                /* Buffer full, process or disconnect */
                process_client(&ctx, c);
                if (c->buf_len >= BUF_SIZE - 1) {
                    close(c->fd);
                    c->in_use = 0;
                }
            } else {
                process_client(&ctx, c);
            }
        }
    }

    /* Graceful shutdown */
    printf("\nShutting down...\n");
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (ctx.clients[i].in_use) {
            close(ctx.clients[i].fd);
            ctx.clients[i].in_use = 0;
        }
    }
    close(ctx.listen_fd);
    db_destroy(ctx.db);
    if (ctx.aof) aof_destroy(ctx.aof);

    return 0;
}
