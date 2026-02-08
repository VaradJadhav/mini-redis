#ifndef EXPIRE_H
#define EXPIRE_H

#include "db.h"

/* Remove expired keys from database. Returns count of keys removed. */
size_t expire_evict(db_t *db);

#endif /* EXPIRE_H */
