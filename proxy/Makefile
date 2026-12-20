CC = gcc
CFLAGS = -Wall -Wextra -O2 -pthread
TUI_CFLAGS = $(shell pkg-config --cflags ncursesw 2>/dev/null)
TUI_LIBS = $(shell pkg-config --libs ncursesw 2>/dev/null || echo -lncursesw)

all: proxy
	sudo ./proxy

proxy: main.c proxy.c cache.c monitor.c proxy.h monitor.h
	$(CC) $(CFLAGS) main.c proxy.c cache.c monitor.c -o proxy

proxy_tui: tui_main.c proxy.c cache.c monitor.c proxy.h monitor.h
	$(CC) $(CFLAGS) $(TUI_CFLAGS) tui_main.c proxy.c cache.c monitor.c -o proxy_tui $(TUI_LIBS)

clean:
	rm -f proxy proxy_tui

.PHONY: all clean