/*
 * Key expiration - evict expired keys from the database.
 */

#include "../include/expire.h"
#include "../include/db.h"

size_t expire_evict(db_t *db) {
    if (!db) return 0;
    return db_evict_expired(db);
}
