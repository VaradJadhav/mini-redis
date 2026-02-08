#ifndef AOF_H
#define AOF_H

#include <stdbool.h>

/* Opaque AOF handle */
typedef struct aof aof_t;

/* Create AOF with given filename. Returns NULL on failure. */
aof_t *aof_create(const char *filename);

/* Destroy AOF and close file */
void aof_destroy(aof_t *aof);

/* Append a write command to AOF. Returns true on success. */
bool aof_append(aof_t *aof, const char *cmd);

/* Replay AOF file, executing commands via callback.
 * callback(db_ctx, argc, argv) - returns 0 on success. */
int aof_replay(aof_t *aof, void *db_ctx,
               int (*callback)(void *, int, char **));

#endif /* AOF_H */
