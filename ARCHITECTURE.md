# mini-redis Architecture & Function Reference

A complete file-by-file breakdown of every function, data structure, and implementation detail.

---

## Table of Contents

1. [src/main.c - Entry Point](#srcmainc---entry-point)
2. [src/db.c - Hash Table Database](#srcdbccc---hash-table-database)
3. [src/server.c - TCP Server & Event Loop](#srcserverc---tcp-server--event-loop)
4. [src/protocol.c - Command Parsing & Execution](#srcprotocolc---command-parsing--execution)
5. [src/aof.c - Append Only File Persistence](#srcaofc---append-only-file-persistence)
6. [src/expire.c - Key Expiration](#srcexpirec---key-expiration)
7. [Data Flow Diagram](#data-flow-diagram)

---

## src/main.c - Entry Point

**Purpose:** Program entry point. Parses CLI arguments and hands off to the server.

### Constants

| Name | Value | Description |
|------|-------|-------------|
| `DEFAULT_HOST` | `"127.0.0.1"` | Default bind address |
| `DEFAULT_PORT` | `6379` | Default listen port |

### Functions

#### `static void usage(const char *prog)`

Prints CLI usage/help text to stderr.

- **Parameters:** `prog` - the program name (`argv[0]`)
- **Side effects:** Writes to stderr

#### `int main(int argc, char *argv[])`

Program entry point.

- **Parses flags:**
  - `-h <host>` - bind address
  - `-p <port>` - port number (validated: 1-65535)
  - `--help` / `-?` - show usage
- **Calls:** `server_run(host, port)` to start the server
- **Returns:** Exit code from `server_run()`, or `1` on argument error

---

## src/db.c - Hash Table Database

**Purpose:** In-memory key-value store backed by a custom hash table with separate chaining.

### Data Structures

#### `entry_t` (Hash Table Entry)

```c
typedef struct entry {
    char *key;           // Heap-allocated key string
    char *value;         // Heap-allocated value string
    time_t expire_at;    // Unix timestamp when key expires (0 = no expiry)
    struct entry *next;  // Next entry in chain (collision list)
} entry_t;
```

Each entry is a node in a singly-linked list. Multiple entries hash to the same bucket and are chained via `next`.

#### `db_t` (Database)

```c
struct db {
    entry_t **buckets;   // Array of pointers to entry chains
    size_t capacity;     // Number of buckets
    size_t count;        // Total number of stored keys
};
```

### Constants

| Name | Value | Description |
|------|-------|-------------|
| `INITIAL_CAPACITY` | `64` | Starting number of hash buckets |
| `LOAD_FACTOR` | `0.75` | Resize threshold (count / capacity) |

### Internal (Static) Functions

#### `static unsigned long hash(const char *str)`

**djb2 hash function** by Dan Bernstein.

- **Algorithm:** `hash = hash * 33 + c` for each character
- **Implementation:** Uses bit shift `(hash << 5) + hash` instead of multiply
- **Returns:** Unsigned long hash value
- **Why djb2:** Simple, fast, good distribution for string keys

#### `static char *strdup_safe(const char *s)`

Safe string duplication using `malloc` + `memcpy`.

- **Returns:** Heap-allocated copy, or `NULL` on failure
- **Why not `strdup`:** `strdup` is POSIX but not C11 standard; this is portable

#### `static bool db_resize(db_t *db, size_t new_capacity)`

Doubles the bucket array when load factor is exceeded.

- **Algorithm:**
  1. Allocate new bucket array with `calloc`
  2. Rehash every entry: `hash(key) % new_capacity`
  3. Re-insert entries into new buckets (head insertion)
  4. Free old bucket array
- **Returns:** `true` on success, `false` if `calloc` fails
- **Complexity:** O(n) where n = total entries

#### `static entry_t **find_entry(db_t *db, const char *key, bool check_expired)`

Core lookup function. Returns pointer-to-pointer to allow in-place removal.

- **Algorithm:**
  1. Compute `hash(key) % capacity` to find bucket
  2. Walk the chain comparing keys with `strcmp`
  3. If `check_expired` is true and the key has expired:
     - Unlink entry from chain
     - Free key, value, entry
     - Decrement count
     - Return `NULL` (lazy expiration)
  4. If found and valid, return `&entry`
- **Returns:** `entry_t **` (pointer to the `next` pointer of the previous node), or `NULL`
- **Why pointer-to-pointer:** Enables O(1) unlink without tracking the previous node

### Public Functions

#### `db_t *db_create(void)`

Creates and initializes a new database.

- **Allocates:** `db_t` struct + bucket array (`calloc` zeros all bucket pointers to NULL)
- **Returns:** Database handle, or `NULL` on allocation failure

#### `void db_destroy(db_t *db)`

Frees all memory: walks every bucket chain, frees each entry's key/value/struct, then frees the bucket array and db struct.

- **Complexity:** O(capacity + n)

#### `bool db_set(db_t *db, const char *key, const char *value)`

Sets key to value. Overwrites existing value if key exists.

- **Algorithm:**
  1. Check load factor; resize (2x) if >= 0.75
  2. Call `find_entry(key, check_expired=true)` for lazy expiry
  3. If key exists: free old value, `strdup_safe` new value
  4. If new key: allocate `entry_t`, dup key+value, insert at head of bucket chain
- **Returns:** `true` on success
- **Memory:** New SET resets `expire_at` to 0

#### `char *db_get(db_t *db, const char *key)`

Retrieves value for key.

- **Calls:** `find_entry(key, check_expired=true)` - triggers lazy expiry
- **Returns:** Pointer to internal value string (caller must NOT free), or `NULL`

#### `bool db_del(db_t *db, const char *key)`

Deletes a key.

- **Algorithm:** Walks bucket chain, unlinks entry, frees key/value/struct
- **Returns:** `true` if key was found and deleted, `false` if not found
- **Note:** Does NOT call `find_entry` - walks chain directly to avoid double-free with expired keys

#### `bool db_exists(db_t *db, const char *key)`

Checks if key exists (and is not expired).

- **Implementation:** Simply `return db_get(db, key) != NULL`
- **Side effect:** Triggers lazy expiry via `db_get`

#### `bool db_expire(db_t *db, const char *key, time_t expire_at)`

Sets an expiration timestamp on an existing key.

- **Calls:** `find_entry(key, check_expired=true)`
- **Sets:** `entry->expire_at = expire_at`
- **Returns:** `true` if key exists and expiry was set, `false` otherwise

#### `time_t db_get_expire(db_t *db, const char *key)`

Gets the expiration timestamp for a key.

- **Calls:** `find_entry(key, check_expired=false)` - does NOT trigger lazy expiry
- **Returns:** Unix timestamp, or `0` if no expiry set

#### `bool db_persist(db_t *db, const char *key)`

Removes expiration from a key (makes it permanent).

- **Implementation:** `return db_expire(db, key, 0)` - sets expire_at to 0

#### `size_t db_size(db_t *db)`

Returns total number of keys in the database.

- **Implementation:** `return db->count`
- **Note:** May include expired keys not yet evicted

#### `size_t db_evict_expired(db_t *db)`

Full scan eviction of all expired keys.

- **Algorithm:**
  1. Get current time once (`time(NULL)`)
  2. Iterate every bucket
  3. Walk each chain; if `expire_at > 0 && expire_at <= now`: unlink, free, decrement count
  4. Advance pointer correctly (only advance if entry was NOT removed)
- **Returns:** Count of evicted keys
- **Complexity:** O(capacity + n)
- **Called by:** `expire_evict()` and indirectly via select() timeout in server

---

## src/server.c - TCP Server & Event Loop

**Purpose:** TCP listener using `select()` for multiplexed I/O across multiple clients.

### Data Structures

#### `client_t` (Per-Client State)

```c
typedef struct {
    int fd;              // Client socket file descriptor
    char buf[BUF_SIZE];  // Receive buffer (accumulates partial reads)
    size_t buf_len;      // Current bytes in buffer
    int in_use;          // 1 = slot active, 0 = free
} client_t;
```

#### `server_ctx_t` (Server Context)

```c
typedef struct {
    int listen_fd;                   // Listening socket
    db_t *db;                        // Database handle
    aof_t *aof;                      // AOF handle (may be NULL)
    client_t clients[MAX_CLIENTS];   // Fixed-size client pool
} server_ctx_t;
```

### Constants

| Name | Value | Description |
|------|-------|-------------|
| `MAX_CLIENTS` | `64` | Maximum concurrent connections |
| `BUF_SIZE` | `4096` | Per-client receive buffer size |
| `AOF_FILE` | `"mini-redis.aof"` | Default AOF filename |

### Globals

#### `static volatile sig_atomic_t g_running`

Flag for the main loop. Set to `0` by the SIGINT handler to trigger graceful shutdown.

### Functions

#### `static void sigint_handler(int sig)`

Signal handler for SIGINT (Ctrl+C).

- **Implementation:** Sets `g_running = 0`
- **Why `sig_atomic_t`:** Guarantees atomic write from signal context

#### `static int aof_replay_callback(void *db_ctx, int argc, char **argv)`

Callback invoked by `aof_replay()` for each line in the AOF file.

- **Handles:**
  - `SET key value` -> calls `db_set(db, key, value)`
  - `DEL key` -> calls `db_del(db, key)`
- **Returns:** `0` on success, `-1` on db_set failure
- **Ignores:** Unknown commands (returns 0)

#### `static void aof_append_cb(void *ctx, const char *cmd)`

Wrapper callback passed to `protocol_execute()`. Bridges the protocol layer to AOF.

- **Casts** `ctx` to `server_ctx_t *` and calls `aof_append(ctx->aof, cmd)`

#### `static void process_client(server_ctx_t *ctx, client_t *c)`

Processes buffered data from a client, extracting and executing complete command lines.

- **Algorithm:**
  1. Search for `\n` in client buffer using `memchr`
  2. If no newline found, return (waiting for more data)
  3. Copy line to local buffer, null-terminate
  4. Remove consumed bytes from client buffer with `memmove`
  5. Call `protocol_execute()` to parse and run the command
  6. Send response back via `send()`
  7. Loop to handle multiple commands in one read
- **Edge cases:**
  - Lines longer than `BUF_SIZE` are truncated
  - If `send()` fails, returns immediately (client disconnected)

#### `int server_run(const char *host, int port)`

Main server function. Sets up everything and runs the event loop.

**Startup sequence:**
1. Install SIGINT handler via `sigaction()`
2. Create database (`db_create()`)
3. Create AOF handle and replay existing AOF file
4. Create TCP socket (`socket(AF_INET, SOCK_STREAM, 0)`)
5. Set `SO_REUSEADDR` to allow quick restart
6. `bind()` to host:port
7. `listen()` with backlog of 32

**Event loop (`while g_running`):**
1. Build `fd_set` with listen socket + all active client sockets
2. Call `select()` with 1-second timeout
3. On timeout: call `expire_evict()` to clean expired keys
4. On `EINTR`: continue (signal interrupted, check `g_running`)
5. If listen socket is readable: `accept()` new connection, find free client slot
6. For each client with readable data:
   - `recv()` into client buffer
   - If `recv <= 0`: close and free slot (client disconnected)
   - Otherwise: call `process_client()` to handle commands
   - If buffer full after processing: force disconnect

**Shutdown sequence:**
1. Print shutdown message
2. Close all active client sockets
3. Close listen socket
4. Destroy database (frees all memory)
5. Destroy AOF handle (closes file)

---

## src/protocol.c - Command Parsing & Execution

**Purpose:** Parses Redis-style text commands and dispatches to database operations.

### Response Format Constants

| Macro | Value | Used For |
|-------|-------|----------|
| `RESP_OK` | `"+OK\r\n"` | Successful write operations |
| `RESP_ERR` | `"-ERR %s\r\n"` | Error messages (format string) |
| `RESP_ONE` | `":1\r\n"` | Integer reply = 1 (true/deleted) |
| `RESP_ZERO` | `":0\r\n"` | Integer reply = 0 (false/not found) |
| `RESP_STR` | `"$%zu\r\n%s\r\n"` | Bulk string (length-prefixed) |

### Data Structures

#### `cmd_t` (Parsed Command)

```c
typedef struct {
    char *argv[MAX_ARGS];  // Array of argument strings (heap-allocated)
    int argc;              // Number of arguments
} cmd_t;
```

### Functions

#### `static void build_aof_cmd(char *buf, size_t size, int argc, char **argv)`

Reconstructs a space-separated command string for AOF logging.

- **Example:** argv = ["SET", "foo", "bar"] -> buf = "SET foo bar"
- **Bounds checking:** Stops if buffer would overflow

#### `int protocol_parse(const char *line, size_t len, cmd_t *cmd)`

Tokenizes a command line into argc/argv.

- **Algorithm:**
  1. Trim trailing `\r\n`
  2. Copy line to heap buffer (preserves original)
  3. Split on spaces/tabs using `strtok_r`
  4. `strdup` each token into `cmd->argv[]`
- **Returns:** `0` on success, `-1` on error or empty line
- **Memory:** Caller must call `protocol_free_cmd()` to free

#### `void protocol_free_cmd(cmd_t *cmd)`

Frees all `strdup`'d argv strings and resets argc to 0.

#### `static size_t execute_cmd(cmd_t *cmd, char *out, size_t out_size, db_t *db, void (*aof_append)(void *, const char *), void *aof_ctx)`

Core command dispatcher. Matches command name (case-insensitive) and calls the appropriate database function.

**Command dispatch table:**

| Command | Validation | DB Call | Response | AOF Logged |
|---------|------------|---------|----------|------------|
| `SET key value` | argc == 3 | `db_set(db, key, value)` | `+OK` | Yes |
| `GET key` | argc == 2 | `db_get(db, key)` | `$len\r\nvalue\r\n` or `$-1` | No |
| `DEL key` | argc == 2 | `db_del(db, key)` | `:1` or `:0` | Yes (if deleted) |
| `EXISTS key` | argc == 2 | `db_exists(db, key)` | `:1` or `:0` | No |
| `EXPIRE key secs` | argc == 3, secs > 0 | `db_expire(db, key, now+secs)` | `:1` or `:0` | No |
| `PING` | any | none | `+PONG` | No |
| `DBSIZE` | any | `db_size(db)` | `:<count>` | No |

- **Default:** Returns `-ERR unknown command`
- **AOF:** Only write commands (SET, DEL) are appended to AOF via the callback

#### `size_t protocol_execute(const char *line, size_t len, char *out, size_t out_size, void *db_ctx, void (*aof_append)(void *, const char *), void *aof_ctx)`

Public entry point. Combines parsing and execution.

- **Algorithm:**
  1. Validate inputs (NULL checks, minimum buffer size)
  2. Cast `db_ctx` to `db_t *`
  3. Call `protocol_parse()` to tokenize
  4. Call `execute_cmd()` to dispatch
  5. Call `protocol_free_cmd()` to clean up
- **Returns:** Number of bytes written to `out`

---

## src/aof.c - Append Only File Persistence

**Purpose:** Logs write commands to disk so the database can be reconstructed after restart.

### Data Structures

#### `aof_t` (AOF Handle)

```c
struct aof {
    FILE *fp;       // File pointer (NULL until first write, lazy open)
    char *filename;  // Heap-allocated filename string
};
```

### Constants

| Name | Value | Description |
|------|-------|-------------|
| `AOF_LINE_BUF` | `4096` | Max line length during replay |

### Functions

#### `aof_t *aof_create(const char *filename)`

Creates an AOF handle.

- **Implementation:** Allocates struct, `strdup`s filename
- **Note:** Does NOT open the file yet (lazy open on first `aof_append`)
- **Why lazy:** Allows `aof_replay()` to read the file first without the append-mode file handle interfering
- **Returns:** AOF handle, or `NULL` on failure

#### `void aof_destroy(aof_t *aof)`

Closes file (if open) and frees all memory.

#### `bool aof_append(aof_t *aof, const char *cmd)`

Appends a command string to the AOF file.

- **Algorithm:**
  1. If file not yet open: `fopen(filename, "a")` (append mode, creates if missing)
  2. `fprintf(fp, "%s\n", cmd)` - write command + newline
  3. `fflush(fp)` - force write to disk immediately
- **Returns:** `true` on success
- **Durability:** `fflush` ensures data reaches the OS (but not necessarily disk - would need `fsync` for that)

#### `static int parse_line(char *line, char *argv[], int max_args)`

Tokenizes a single AOF line into argv (in-place, modifies the string).

- **Uses:** `strtok_r` with space/tab/newline delimiters
- **Returns:** argc (number of tokens)
- **Note:** Tokens point into the original `line` buffer (no allocation)

#### `int aof_replay(aof_t *aof, void *db_ctx, int (*callback)(void *, int, char **))`

Reads the AOF file and replays each command via callback.

- **Algorithm:**
  1. Open file for reading (`fopen("r")`)
  2. If file doesn't exist (`ENOENT`): return 0 (fresh start, not an error)
  3. Read lines with `fgets`
  4. Trim trailing whitespace
  5. Parse into argc/argv with `parse_line`
  6. Invoke `callback(db_ctx, argc, argv)` for each line
  7. Stop on callback error
- **Returns:** `0` on success, `-1` on error
- **File handle:** Opens a separate read-mode FILE (doesn't use `aof->fp`)

---

## src/expire.c - Key Expiration

**Purpose:** Thin wrapper that provides the expiration eviction API.

### Functions

#### `size_t expire_evict(db_t *db)`

Removes all expired keys from the database.

- **Implementation:** Delegates to `db_evict_expired(db)` in db.c
- **Returns:** Number of keys evicted
- **Called by:** The server's select() timeout (every 1 second)

### Expiration Strategy

mini-redis uses a **dual strategy** for expiring keys:

1. **Lazy expiration** (in `db.c`): When a key is accessed via `db_get`, `db_set`, `db_exists`, or `db_expire`, the `find_entry()` function checks if the key has expired and removes it on the spot. This is O(1) per access.

2. **Periodic eviction** (via `expire_evict`): Every time `select()` times out (1-second interval), the server calls `expire_evict()` which does a full table scan to remove all expired keys. This catches keys that are never accessed again.

---

## Data Flow Diagram

### Client Request Flow

```
Client (netcat/redis-cli)
    │
    │  TCP connection
    ▼
server.c: select() detects readable fd
    │
    │  recv() into client_t.buf
    ▼
server.c: process_client()
    │
    │  Extract line up to '\n'
    ▼
protocol.c: protocol_execute()
    │
    ├── protocol_parse()     → tokenize "SET foo bar" into argv
    │
    ├── execute_cmd()        → dispatch to db_set/db_get/etc.
    │       │
    │       ├── db.c calls   → hash table operations
    │       │
    │       └── aof_append_cb() → log "SET foo bar" to AOF
    │               │
    │               └── aof.c: aof_append() → fprintf to file
    │
    └── format response      → "+OK\r\n"
    │
    │  send() response to client
    ▼
Client receives "+OK\r\n"
```

### Startup Flow

```
main.c: main()
    │
    ├── Parse CLI args (-h, -p)
    │
    └── server_run(host, port)
            │
            ├── db_create()         → allocate hash table
            │
            ├── aof_create()        → prepare AOF handle
            │
            ├── aof_replay()        → read AOF file line by line
            │       │
            │       └── aof_replay_callback()
            │               │
            │               └── db_set() / db_del()  → rebuild state
            │
            ├── socket/bind/listen  → start TCP server
            │
            └── select() loop       → serve clients
```

### Shutdown Flow

```
SIGINT (Ctrl+C)
    │
    └── sigint_handler() sets g_running = 0
            │
            └── select() loop exits
                    │
                    ├── Close all client sockets
                    ├── Close listen socket
                    ├── db_destroy()    → free all entries + buckets
                    └── aof_destroy()   → fclose + free
```
