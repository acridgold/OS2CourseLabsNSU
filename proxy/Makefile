CC = gcc
CFLAGS = -Wall -Wextra -O2 -pthread

all: proxy
	sudo ./proxy

proxy: main.c proxy.c cache.c proxy.h
	$(CC) $(CFLAGS) main.c proxy.c cache.c -o proxy

clean:
	rm -f proxy

.PHONY: all clean