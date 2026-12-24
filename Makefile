CC ?= gcc
CFLAGS ?= -g -O1
ALL_CFLAGS = -std=gnu99 -Wall -Wextra -pedantic $(CFLAGS)

PROGS = uqllmclient uqllmserver
CLIENT_OBJS = uqllmclient.o http.o memory.o sockets.o
SERVER_OBJS = uqllmserver.o http.o json.o memory.o sockets.o
OBJS = $(sort $(CLIENT_OBJS) $(SERVER_OBJS))
DEPS = $(OBJS:.o=.d)

.PHONY: all test clean
.DEFAULT_GOAL := all

all: $(PROGS)

uqllmclient: $(CLIENT_OBJS)
	$(CC) $(ALL_CFLAGS) -o $@ $(CLIENT_OBJS) $(LDFLAGS)

uqllmserver: $(SERVER_OBJS)
	$(CC) $(ALL_CFLAGS) -pthread -o $@ $(SERVER_OBJS) $(LDFLAGS)

# The page that GET / returns
uqllmserver.o: CPPFLAGS += '-DHOME_PAGE="$(CURDIR)/home.html"'
uqllmserver.o: Makefile

# -MMD writes the header files that each source file uses to a .d file
%.o: %.c
	$(CC) $(ALL_CFLAGS) $(CPPFLAGS) -pthread -MMD -MP -c -o $@ $<

test: $(PROGS)
	python3 tests/run_tests.py

clean:
	rm -f $(PROGS) $(OBJS) $(DEPS)

-include $(DEPS)
