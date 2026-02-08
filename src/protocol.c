/*
 * Redis-style text protocol: parse commands and execute against database.
 */

#include "../include/protocol.h"
#include "../include/db.h"
#include "../include/expire.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <time.h>

/* Response literals */
#define RESP_OK     "+OK\r\n"
#define RESP_NIL    "(nil)"
#define RESP_ERR    "-ERR %s\r\n"
#define RESP_ONE    ":1\r\n"
#define RESP_ZERO   ":0\r\n"
#define RESP_STR    "$%zu\r\n%s\r\n"

/* Build AOF command string for replay (simple format: SET key value, etc.) */
static void build_aof_cmd(char *buf, size_t size, int argc, char **argv) {
    buf[0] = '\0';
    for (int i = 0; i < argc && size > 0; i++) {
        size_t len = strlen(argv[i]);
        if (len + 2 > size) break;
        if (i > 0) strcat(buf, " ");
        strcat(buf, argv[i]);
        size -= len + 1;
    }
}

int protocol_parse(const char *line, size_t len, cmd_t *cmd) {
    if (!line || !cmd) return -1;

    cmd->argc = 0;
    memset(cmd->argv, 0, sizeof(cmd->argv));

    /* Trim trailing newline/cr */
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) len--;
    if (len == 0) return -1;

    /* Simple split on spaces */
    char *copy = malloc(len + 1);
    if (!copy) return -1;
    memcpy(copy, line, len);
    copy[len] = '\0';

    char *save = NULL;
    char *tok = strtok_r(copy, " \t", &save);
    while (tok && cmd->argc < MAX_ARGS) {
        cmd->argv[cmd->argc] = strdup(tok);
        if (!cmd->argv[cmd->argc]) {
            protocol_free_cmd(cmd);
            free(copy);
            return -1;
        }
        cmd->argc++;
        tok = strtok_r(NULL, " \t", &save);
    }
    free(copy);
    return cmd->argc > 0 ? 0 : -1;
}

void protocol_free_cmd(cmd_t *cmd) {
    if (!cmd) return;
    for (int i = 0; i < cmd->argc; i++) {
        free(cmd->argv[i]);
        cmd->argv[i] = NULL;
    }
    cmd->argc = 0;
}

/* Execute parsed command, write response to out. Returns bytes written. */
static size_t execute_cmd(cmd_t *cmd, char *out, size_t out_size,
                          db_t *db, void (*aof_append)(void *, const char *),
                          void *aof_ctx) {
    if (cmd->argc == 0) {
        return snprintf(out, out_size, RESP_ERR, "empty command");
    }

    char *cmd_name = cmd->argv[0];
    int n = snprintf(out, out_size, RESP_ERR, "unknown command");

    /* SET key value */
    if (strcasecmp(cmd_name, "SET") == 0) {
        if (cmd->argc != 3) {
            n = snprintf(out, out_size, RESP_ERR, "SET requires key and value");
        } else if (db_set(db, cmd->argv[1], cmd->argv[2])) {
            if (aof_append) {
                char aof_buf[MAX_CMD_LINE];
                build_aof_cmd(aof_buf, sizeof(aof_buf), cmd->argc, cmd->argv);
                aof_append(aof_ctx, aof_buf);
            }
            n = snprintf(out, out_size, RESP_OK);
        } else {
            n = snprintf(out, out_size, RESP_ERR, "SET failed");
        }
    }
    /* GET key */
    else if (strcasecmp(cmd_name, "GET") == 0) {
        if (cmd->argc != 2) {
            n = snprintf(out, out_size, RESP_ERR, "GET requires key");
        } else {
            char *val = db_get(db, cmd->argv[1]);
            if (val) {
                n = snprintf(out, out_size, RESP_STR, strlen(val), val);
            } else {
                n = snprintf(out, out_size, "$-1\r\n");  /* Redis style nil */
            }
        }
    }
    /* DEL key */
    else if (strcasecmp(cmd_name, "DEL") == 0) {
        if (cmd->argc != 2) {
            n = snprintf(out, out_size, RESP_ERR, "DEL requires key");
        } else {
            bool deleted = db_del(db, cmd->argv[1]);
            if (aof_append && deleted) {
                char aof_buf[MAX_CMD_LINE];
                build_aof_cmd(aof_buf, sizeof(aof_buf), cmd->argc, cmd->argv);
                aof_append(aof_ctx, aof_buf);
            }
            n = snprintf(out, out_size, deleted ? RESP_ONE : RESP_ZERO);
        }
    }
    /* EXISTS key */
    else if (strcasecmp(cmd_name, "EXISTS") == 0) {
        if (cmd->argc != 2) {
            n = snprintf(out, out_size, RESP_ERR, "EXISTS requires key");
        } else {
            bool exists = db_exists(db, cmd->argv[1]);
            n = snprintf(out, out_size, exists ? RESP_ONE : RESP_ZERO);
        }
    }
    /* EXPIRE key seconds */
    else if (strcasecmp(cmd_name, "EXPIRE") == 0) {
        if (cmd->argc != 3) {
            n = snprintf(out, out_size, RESP_ERR, "EXPIRE requires key and seconds");
        } else {
            long seconds = strtol(cmd->argv[2], NULL, 10);
            if (seconds <= 0) {
                n = snprintf(out, out_size, RESP_ERR, "invalid expire time");
            } else {
                time_t expire_at = time(NULL) + seconds;
                bool ok = db_expire(db, cmd->argv[1], expire_at);
                n = snprintf(out, out_size, ok ? RESP_ONE : RESP_ZERO);
            }
        }
    }
    /* PING */
    else if (strcasecmp(cmd_name, "PING") == 0) {
        n = snprintf(out, out_size, "+PONG\r\n");
    }
    /* DBSIZE - for testing */
    else if (strcasecmp(cmd_name, "DBSIZE") == 0) {
        n = snprintf(out, out_size, ":%zu\r\n", db_size(db));
    }

    return (size_t)n;
}

size_t protocol_execute(const char *line, size_t len, char *out, size_t out_size,
                        void *db_ctx, void (*aof_append)(void *, const char *),
                        void *aof_ctx) {
    if (!line || !out || out_size < 32 || !db_ctx) return 0;

    db_t *db = (db_t *)db_ctx;
    cmd_t cmd = {0};

    if (protocol_parse(line, len, &cmd) != 0) {
        return snprintf(out, out_size, RESP_ERR, "parse error");
    }

    size_t n = execute_cmd(&cmd, out, out_size, db, aof_append, aof_ctx);
    protocol_free_cmd(&cmd);
    return n;
}
