# mini-redis Makefile

CC = gcc
CFLAGS = -Wall -Wextra -std=c11 -O2 -I.
LDFLAGS =

SRCDIR = src
SOURCES = $(SRCDIR)/main.c $(SRCDIR)/server.c $(SRCDIR)/db.c \
          $(SRCDIR)/protocol.c $(SRCDIR)/aof.c $(SRCDIR)/expire.c
TARGET = mini-redis

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(SOURCES)
	$(CC) $(CFLAGS) -o $@ $(SOURCES) $(LDFLAGS)

clean:
	rm -f $(TARGET)
	rm -f mini-redis.aof
