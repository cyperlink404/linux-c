CC       ?= cc
CFLAGS   ?= -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -Wpedantic -O2 -g
LDFLAGS  ?=
LDLIBS   ?= -pthread -lrt

BIN  := bin
SRCS := $(wildcard examples/*/*.c)
BINS := $(patsubst examples/%.c,$(BIN)/%,$(SRCS))
RUNS := $(patsubst examples/%.c,run-%,$(SRCS))

all: $(BINS)

$(BIN)/%: examples/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS) $(LDLIBS)

$(RUNS): run-%: $(BIN)/%
	./$(BIN)/$* $(ARGS)

clean:
	rm -rf $(BIN)

.PHONY: all clean $(RUNS)
