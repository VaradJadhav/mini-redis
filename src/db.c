/*
 * In-memory key-value database using a simple hash table.
 * Keys and values are strings. No external dependencies.
 */

#include "../include/db.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define INITIAL_CAPACITY 64
#define LOAD_FACTOR 0.75

/* Hash table entry */
typedef struct entry {
    char *key;
    char *value;
    time_t expire_at;  /* 0 means no expiration */
    struct entry *next;
} entry_t;

struct db {
    entry_t **buckets;
    size_t capacity;
    size_t count;
};

/* djb2 hash function */
static unsigned long hash(const char *str) {
    unsigned long hash = 5381;
    int c;
    while ((c = (unsigned char)*str++)) {
        hash = ((hash << 5) + hash) + c;
    }
    return hash;
}

/* Create a copy of string, or NULL on failure */
static char *strdup_safe(const char *s) {
    if (!s) return NULL;
    size_t len = strlen(s) + 1;
    char *dup = malloc(len);
    if (dup) memcpy(dup, s, len);
    return dup;
}

/* Resize hash table when load factor exceeded */
static bool db_resize(db_t *db, size_t new_capacity) {
    entry_t **new_buckets = calloc(new_capacity, sizeof(entry_t *));
    if (!new_buckets) return false;

    for (size_t i = 0; i < db->capacity; i++) {
        entry_t *e = db->buckets[i];
        while (e) {
            entry_t *next = e->next;
            unsigned long idx = hash(e->key) % new_capacity;
            e->next = new_buckets[idx];
            new_buckets[idx] = e;
            e = next;
        }
    }

    free(db->buckets);
    db->buckets = new_buckets;
    db->capacity = new_capacity;
    return true;
}

db_t *db_create(void) {
    db_t *db = malloc(sizeof(db_t));
    if (!db) return NULL;

    db->capacity = INITIAL_CAPACITY;
    db->count = 0;
    db->buckets = calloc(db->capacity, sizeof(entry_t *));
    if (!db->buckets) {
        free(db);
        return NULL;
    }
    return db;
}

void db_destroy(db_t *db) {
    if (!db) return;

    for (size_t i = 0; i < db->capacity; i++) {
        entry_t *e = db->buckets[i];
        while (e) {
            entry_t *next = e->next;
            free(e->key);
            free(e->value);
            free(e);
            e = next;
        }
    }
    free(db->buckets);
    free(db);
}

/* Find entry for key, optionally checking expiration */
static entry_t **find_entry(db_t *db, const char *key, bool check_expired) {
    unsigned long idx = hash(key) % db->capacity;
    entry_t **pp = &db->buckets[idx];

    while (*pp) {
        if (strcmp((*pp)->key, key) == 0) {
            if (check_expired && (*pp)->expire_at && (*pp)->expire_at <= time(NULL)) {
                /* Expired - remove entry */
                entry_t *e = *pp;
                *pp = e->next;
                free(e->key);
                free(e->value);
                free(e);
                db->count--;
                return NULL;
            }
            return pp;
        }
        pp = &(*pp)->next;
    }
    return NULL;
}

bool db_set(db_t *db, const char *key, const char *value) {
    if (!db || !key || !value) return false;

    /* Check load factor and resize if needed */
    if ((double)(db->count + 1) / db->capacity >= LOAD_FACTOR) {
        if (!db_resize(db, db->capacity * 2)) return false;
    }

    entry_t **pp = find_entry(db, key, true);
    if (pp) {
        /* Update existing */
        free((*pp)->value);
        (*pp)->value = strdup_safe(value);
        return (*pp)->value != NULL;
    }

    /* Insert new */
    entry_t *e = malloc(sizeof(entry_t));
    if (!e) return false;

    e->key = strdup_safe(key);
    e->value = strdup_safe(value);
    e->expire_at = 0;
    if (!e->key || !e->value) {
        free(e->key);
        free(e->value);
        free(e);
        return false;
    }

    unsigned long idx = hash(key) % db->capacity;
    e->next = db->buckets[idx];
    db->buckets[idx] = e;
    db->count++;
    return true;
}

char *db_get(db_t *db, const char *key) {
    if (!db || !key) return NULL;

    entry_t **pp = find_entry(db, key, true);
    if (!pp || !*pp) return NULL;
    return (*pp)->value;
}

bool db_del(db_t *db, const char *key) {
    if (!db || !key) return false;

    unsigned long idx = hash(key) % db->capacity;
    entry_t **pp = &db->buckets[idx];

    while (*pp) {
        if (strcmp((*pp)->key, key) == 0) {
            entry_t *e = *pp;
            *pp = e->next;
            free(e->key);
            free(e->value);
            free(e);
            db->count--;
            return true;
        }
        pp = &(*pp)->next;
    }
    return false;
}

bool db_exists(db_t *db, const char *key) {
    return db_get(db, key) != NULL;
}

bool db_expire(db_t *db, const char *key, time_t expire_at) {
    if (!db || !key) return false;

    entry_t **pp = find_entry(db, key, true);
    if (!pp || !*pp) return false;

    (*pp)->expire_at = expire_at;
    return true;
}

time_t db_get_expire(db_t *db, const char *key) {
    if (!db || !key) return 0;

    entry_t **pp = find_entry(db, key, false);
    if (!pp || !*pp) return 0;
    return (*pp)->expire_at;
}

bool db_persist(db_t *db, const char *key) {
    return db_expire(db, key, 0);
}

size_t db_size(db_t *db) {
    return db ? db->count : 0;
}

size_t db_evict_expired(db_t *db) {
    if (!db) return 0;

    time_t now = time(NULL);
    size_t evicted = 0;

    for (size_t i = 0; i < db->capacity; i++) {
        entry_t **pp = &db->buckets[i];
        while (*pp) {
            if ((*pp)->expire_at && (*pp)->expire_at <= now) {
                entry_t *e = *pp;
                *pp = e->next;
                free(e->key);
                free(e->value);
                free(e);
                db->count--;
                evicted++;
            } else {
                pp = &(*pp)->next;
            }
        }
    }
    return evicted;
}
