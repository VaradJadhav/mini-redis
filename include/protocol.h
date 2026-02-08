#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stddef.h>

/* Maximum command line length */
#define MAX_CMD_LINE 1024

/* Maximum number of arguments in a command */
#define MAX_ARGS 32

/* Parsed command structure */
typedef struct {
    char *argv[MAX_ARGS];
    int argc;
} cmd_t;

/* Parse a command line into argc/argv. Returns 0 on success, -1 on error.
 * Caller must call protocol_free_cmd() to free parsed arguments. */
int protocol_parse(const char *line, size_t len, cmd_t *cmd);

/* Free memory allocated for parsed command */
void protocol_free_cmd(cmd_t *cmd);

/* Execute command and write response to buffer. Returns bytes written.
 * Buffer must be at least MAX_CMD_LINE bytes.
 * aof_append may be NULL to disable AOF; aof_ctx is passed to aof_append callback. */
size_t protocol_execute(const char *line, size_t len, char *out, size_t out_size,
                        void *db_ctx, void (*aof_append)(void *, const char *),
                        void *aof_ctx);

#endif /* PROTOCOL_H */
