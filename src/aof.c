/*
 * Append Only File (AOF) persistence.
 * Logs write commands and replays on startup.
 */

#include "../include/aof.h"
#include "../include/db.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>

#define AOF_LINE_BUF 4096

struct aof {
    FILE *fp;
    char *filename;
};

aof_t *aof_create(const char *filename) {
    if (!filename) return NULL;

    aof_t *aof = malloc(sizeof(aof_t));
    if (!aof) return NULL;

    aof->filename = strdup(filename);
    if (!aof->filename) {
        free(aof);
        return NULL;
    }

    /* Open lazily on first append - allows replay before any writes */
    aof->fp = NULL;

    return aof;
}

void aof_destroy(aof_t *aof) {
    if (!aof) return;
    if (aof->fp) fclose(aof->fp);
    free(aof->filename);
    free(aof);
}

bool aof_append(aof_t *aof, const char *cmd) {
    if (!aof || !cmd) return false;

    /* Open for append on first write */
    if (!aof->fp) {
        aof->fp = fopen(aof->filename, "a");
        if (!aof->fp) return false;
    }

    /* Write command + newline */
    if (fprintf(aof->fp, "%s\n", cmd) < 0) return false;
    if (fflush(aof->fp) != 0) return false;
    return true;
}

/* Parse line into argc/argv (max 32 args). Returns argc, or -1 on error. */
static int parse_line(char *line, char *argv[], int max_args) {
    int argc = 0;
    char *save = NULL;
    char *tok = strtok_r(line, " \t\n\r", &save);

    while (tok && argc < max_args) {
        argv[argc++] = tok;
        tok = strtok_r(NULL, " \t\n\r", &save);
    }
    return argc;
}

int aof_replay(aof_t *aof, void *db_ctx,
               int (*callback)(void *, int, char **)) {
    if (!aof || !db_ctx || !callback) return -1;

    /* Replay uses read mode - open file for reading */
    FILE *fp = fopen(aof->filename, "r");
    if (!fp) {
        if (errno == ENOENT) return 0;  /* No file = empty, success */
        return -1;
    }

    char line[AOF_LINE_BUF];
    char *argv[32];
    int err = 0;

    while (fgets(line, sizeof(line), fp)) {
        /* Trim trailing newline */
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
            line[--len] = '\0';
        }
        if (len == 0) continue;

        int argc = parse_line(line, argv, 32);
        if (argc <= 0) continue;

        if (callback(db_ctx, argc, argv) != 0) {
            err = -1;
            break;
        }
    }

    fclose(fp);
    return err;
}
