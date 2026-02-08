#ifndef DB_H
#define DB_H

/* In-memory key-value database with hash table */

#include <stddef.h>
#include <stdbool.h>
#include <time.h>

/* Opaque database handle */
typedef struct db db_t;

/* Create a new database instance. Returns NULL on failure. */
db_t *db_create(void);

/* Destroy database and free all memory */
void db_destroy(db_t *db);

/* Set key to value. Overwrites if key exists. Returns true on success. */
bool db_set(db_t *db, const char *key, const char *value);

/* Get value for key. Returns NULL if key not found. Caller must not free. */
char *db_get(db_t *db, const char *key);

/* Delete key. Returns true if key was deleted, false if not found. */
bool db_del(db_t *db, const char *key);

/* Check if key exists. Returns true if key exists. */
bool db_exists(db_t *db, const char *key);

/* Set expiration timestamp for key. Returns true on success. */
bool db_expire(db_t *db, const char *key, time_t expire_at);

/* Get expiration timestamp. Returns 0 if no expiration. */
time_t db_get_expire(db_t *db, const char *key);

/* Remove expiration from key. Returns true on success. */
bool db_persist(db_t *db, const char *key);

/* Get number of keys in database */
size_t db_size(db_t *db);

/* Remove all expired keys. Returns count of keys removed. */
size_t db_evict_expired(db_t *db);

#endif /* DB_H */
