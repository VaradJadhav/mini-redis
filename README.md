# mini-redis

A minimal Redis-like in-memory key-value database implemented in pure C (C11).

## Overview

mini-redis provides a TCP server that accepts Redis-style text commands for storing and retrieving string key-value pairs. It supports:

- **In-memory hash table** – Fast string-to-string storage
- **TCP server** – POSIX sockets with `select()` event loop
- **Concurrent clients** – Multiple simultaneous connections
- **Key expiration** – Time-to-live via `EXPIRE`
- **AOF persistence** – Append-only file logging and replay
- **Graceful shutdown** – SIGINT handling with clean exit

## Build

```bash
make
```

## Run

```bash
./mini-redis
```

Options:
- `-h host` – Bind address (default: 127.0.0.1)
- `-p port` – Port number (default: 6379)

Example:
```bash
./mini-redis -h 0.0.0.0 -p 6379
```

## Commands

| Command | Description | Example |
|---------|-------------|---------|
| `SET key value` | Set key to value | `SET foo bar` |
| `GET key` | Get value for key | `GET foo` |
| `DEL key` | Delete key | `DEL foo` |
| `EXISTS key` | Check if key exists | `EXISTS foo` |
| `EXPIRE key seconds` | Set TTL in seconds | `EXPIRE foo 60` |
| `PING` | Health check | `PING` |
| `DBSIZE` | Number of keys | `DBSIZE` |

## Protocol

- Commands are space-separated, ending with `\n` (or `\r\n`)
- Responses follow Redis-style format:
  - `+OK` – Success
  - `-ERR <message>` – Error
  - `$<len>\r\n<data>\r\n` – Bulk string
  - `$-1` – Nil/null

## Example Usage

### Using netcat

```bash
$ nc localhost 6379
PING
+PONG
SET mykey myvalue
+OK
GET mykey
$8
myvalue
DEL mykey
:1
GET mykey
$-1
```

### Using redis-cli

```bash
$ redis-cli -p 6379
127.0.0.1:6379> SET foo bar
OK
127.0.0.1:6379> GET foo
"bar"
127.0.0.1:6379> EXPIRE foo 10
(integer) 1
127.0.0.1:6379> EXISTS foo
(integer) 1
```

## Architecture

```
┌─────────────┐     ┌──────────────┐     ┌─────────────┐
│   Clients   │     │    Server    │     │  Database   │
│  (netcat,   │────▶│  select()    │────▶│  Hash Table │
│  redis-cli) │     │  event loop  │     │  + Expiry   │
└─────────────┘     └──────────────┘     └─────────────┘
                            │                     │
                            │                     │
                            ▼                     ▼
                    ┌──────────────┐     ┌─────────────┐
                    │  Protocol    │     │     AOF     │
                    │  Parser      │     │  Persistence│
                    └──────────────┘     └─────────────┘
```

- **server.c** – TCP listener, `select()` loop, client management
- **db.c** – Hash table (djb2, chaining), set/get/del/expire
- **protocol.c** – Command parsing and execution
- **aof.c** – Append-only file for SET/DEL, replay on startup
- **expire.c** – Evict expired keys (lazy + periodic)

## Project Structure

```
mini-redis/
├── src/
│   ├── main.c       # Entry point, argument parsing
│   ├── server.c     # TCP server, select loop
│   ├── db.c         # Hash table, key-value store
│   ├── protocol.c   # Command parsing, responses
│   ├── aof.c        # AOF persistence
│   └── expire.c     # Key expiration
├── include/
│   ├── db.h
│   ├── server.h
│   ├── protocol.h
│   ├── aof.h
│   └── expire.h
├── Makefile
└── README.md
```

## License

MIT
