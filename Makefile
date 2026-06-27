CC      = gcc
CFLAGS  = -std=c11 -Wall -Wextra -O2 $(shell pkg-config --cflags libadwaita-1 gtk4 gio-2.0)
LDFLAGS = $(shell pkg-config --libs libadwaita-1 gtk4 gio-2.0)

SRCS = src/main.c src/window.c src/bluetooth.c src/audio.c src/config.c
OBJS = $(SRCS:.c=.o)
BIN  = build/big-headphones

.PHONY: all clean run install-deps

all: $(BIN)

$(BIN): $(OBJS)
	@mkdir -p build
	$(CC) $(OBJS) -o $@ $(LDFLAGS)

src/%.o: src/%.c
	$(CC) $(CFLAGS) -c $< -o $@

run: $(BIN)
	./$(BIN)

clean:
	rm -rf build src/*.o

install-deps:
	@echo "Install build dependencies:"
	@echo "  sudo apt install libadwaita-1-dev libgtk-4-dev libglib2.0-dev"
