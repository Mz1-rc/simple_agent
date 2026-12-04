# simple-agent-c - MinGW-w64 / MSYS2 build
#
#   make          -> simple-agent.exe (GUI) + simple-agent-cli.exe (console)
#   make test     -> run the built-in self test
#   make clean
#
# Zero third-party dependencies: WinHTTP for TLS/HTTP, Win32 for the UI.

CC      ?= gcc
WINDRES ?= windres
CFLAGS  ?= -O2
CFLAGS  += -std=c11 -Wall -Wextra -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -Isrc
LDLIBS  = -lwinhttp -lshell32 -lole32 -lcomctl32 -lgdi32 -luser32 -luxtheme -ladvapi32

COMMON = src/util.c src/json.c src/http.c src/tools.c src/config.c src/agent.c
GUI    = src/ui.c src/main_gui.c res.o
CLI    = src/cli.c src/selftest.c src/main_cli.c

all: simple-agent.exe simple-agent-cli.exe

simple-agent.exe: $(COMMON) $(GUI)
	$(CC) $(CFLAGS) -mwindows -municode -o $@ $(COMMON) $(GUI) $(LDLIBS)

res.o: res/app.rc res/app.manifest icon.ico
	$(WINDRES) -I. -Ires res/app.rc -O coff -o $@

simple-agent-cli.exe: $(COMMON) $(CLI)
	$(CC) $(CFLAGS) -o $@ $(COMMON) $(CLI) $(LDLIBS)

test: simple-agent-cli.exe
	./simple-agent-cli.exe --selftest

clean:
	rm -f *.o *.exe
	rm -rf build

.PHONY: all test clean
