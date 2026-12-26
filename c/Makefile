# Plain-make build (POSIX). CMake is the recommended build; see README.md.
CC ?= cc
CFLAGS ?= -O2
override CFLAGS += -std=c99 -Wall -Wextra -Wpedantic -Iinclude $(shell pkg-config --cflags libcurl)
override LDLIBS += $(shell pkg-config --libs libcurl) -lm

all: libzerexa_partner.a

libzerexa_partner.a: src/zerexa_partner.o
	$(AR) rcs $@ $^

src/zerexa_partner.o: src/zerexa_partner.c include/zerexa_partner.h
	$(CC) $(CFLAGS) -D_POSIX_C_SOURCE=200809L -c -o $@ $<

test: tests/test_client
	./tests/test_client

tests/test_client: tests/test_client.c libzerexa_partner.a
	$(CC) $(CFLAGS) -D_POSIX_C_SOURCE=200809L -o $@ $< libzerexa_partner.a $(LDLIBS) -lpthread

clean:
	rm -f src/*.o libzerexa_partner.a tests/test_client

.PHONY: all test clean
