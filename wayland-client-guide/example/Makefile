CC ?= cc
CFLAGS ?= -std=c11 -Wall -Wextra -O2 -g
PKG_CONFIG ?= pkg-config
WAYLAND_CFLAGS := $(shell $(PKG_CONFIG) --cflags wayland-client)
WAYLAND_LIBS   := $(shell $(PKG_CONFIG) --libs wayland-client)

.PHONY: all clean

all: list_globals

list_globals: list_globals.c
	$(CC) $(CFLAGS) $(WAYLAND_CFLAGS) -o $@ $< $(WAYLAND_LIBS)

clean:
	rm -f list_globals
