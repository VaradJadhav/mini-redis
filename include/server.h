#ifndef SERVER_H
#define SERVER_H

/* Run the server on given port. Blocks until shutdown. Returns 0 on success. */
int server_run(const char *host, int port);

#endif /* SERVER_H */
