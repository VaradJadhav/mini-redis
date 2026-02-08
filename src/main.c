/*
 * mini-redis - Minimal Redis-like in-memory key-value database
 */

#include "../include/server.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEFAULT_HOST "127.0.0.1"
#define DEFAULT_PORT 6379

static void usage(const char *prog) {
    fprintf(stderr, "Usage: %s [-h host] [-p port]\n", prog);
    fprintf(stderr, "  -h host   Bind address (default: 127.0.0.1)\n");
    fprintf(stderr, "  -p port   Port number (default: 6379)\n");
}

int main(int argc, char *argv[]) {
    const char *host = DEFAULT_HOST;
    int port = DEFAULT_PORT;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "Error: -h requires argument\n");
                usage(argv[0]);
                return 1;
            }
            host = argv[++i];
        } else if (strcmp(argv[i], "-p") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "Error: -p requires argument\n");
                usage(argv[0]);
                return 1;
            }
            port = atoi(argv[++i]);
            if (port <= 0 || port > 65535) {
                fprintf(stderr, "Error: invalid port %d\n", port);
                return 1;
            }
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-?") == 0) {
            usage(argv[0]);
            return 0;
        }
    }

    return server_run(host, port);
}
