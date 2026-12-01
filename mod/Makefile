CC      = i686-w64-mingw32-gcc
CFLAGS  = -O2 -Wall -Wextra -std=gnu11 -msse2 -mfpmath=sse
LDFLAGS = -shared -static-libgcc -Wl,--enable-stdcall-fixup -Wl,--kill-at -s
GAME    = ../Need for Speed Hot Pursuit

LOADER_SRC = src/loader.c
LOGIC_SRC  = $(wildcard src/logic/*.c)
HEADERS    = src/game.h src/host_api.h $(wildcard src/logic/*.h) $(wildcard third_party/nuklear/*.h)

all: build/dinput8.dll build/walkaround_logic.dll

build/dinput8.dll: $(LOADER_SRC) $(HEADERS) src/dinput8.def
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ $(LOADER_SRC) src/dinput8.def $(LDFLAGS)

build/walkaround_logic.dll: $(LOGIC_SRC) $(HEADERS)
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ $(LOGIC_SRC) $(LDFLAGS)

# Hot reload: just copy the logic DLL over; the running game picks it up within ~0.5s.
logic: build/walkaround_logic.dll
	cp build/walkaround_logic.dll "$(GAME)/walkaround_logic.dll.tmp"
	mv -f "$(GAME)/walkaround_logic.dll.tmp" "$(GAME)/walkaround_logic.dll"

# Loader changes require restarting the game.
install: all logic
	cp build/dinput8.dll "$(GAME)/dinput8.dll.tmp"
	mv -f "$(GAME)/dinput8.dll.tmp" "$(GAME)/dinput8.dll"

uninstall:
	rm -f "$(GAME)/dinput8.dll" "$(GAME)/walkaround_logic.dll" "$(GAME)"/walkaround_logic.loaded*.dll "$(GAME)/walkaround.log"

clean:
	rm -rf build

.PHONY: all logic install uninstall clean
