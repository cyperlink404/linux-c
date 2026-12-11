WAYLAND_SCANNER ?= wayland-scanner
CC ?= cc
CFLAGS ?= -std=gnu11 -Wall -Wextra -g -O2

SERVER_CFLAGS := $(shell pkg-config --cflags wayland-server)
SERVER_LIBS   := $(shell pkg-config --libs wayland-server)
CLIENT_CFLAGS := $(shell pkg-config --cflags wayland-client)
CLIENT_LIBS   := $(shell pkg-config --libs wayland-client)

.PHONY: all clean run-server run-client

all: server client

hello-server-protocol.h: hello.xml
	$(WAYLAND_SCANNER) server-header $< $@

hello-client-protocol.h: hello.xml
	$(WAYLAND_SCANNER) client-header $< $@

hello-protocol.c: hello.xml
	$(WAYLAND_SCANNER) private-code $< $@

server: server.c hello-protocol.c hello-server-protocol.h
	$(CC) $(CFLAGS) $(SERVER_CFLAGS) -o $@ server.c hello-protocol.c $(SERVER_LIBS)

client: client.c hello-protocol.c hello-client-protocol.h
	$(CC) $(CFLAGS) $(CLIENT_CFLAGS) -o $@ client.c hello-protocol.c $(CLIENT_LIBS)

run-server: server
	./server

run-client: client
	./client

clean:
	rm -f server client hello-server-protocol.h hello-client-protocol.h hello-protocol.c
