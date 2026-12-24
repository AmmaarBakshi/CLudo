# CLudo - pure C, no dependencies.
#   make            build ./cludo (cludo.exe on Windows)
#   make test       build and run every test program (try: make -j test)
#   make debug      build with AddressSanitizer/UBSan (Linux, macOS)
#   make install    copy to $(PREFIX)/bin
# On Windows use mingw32-make, or run build.bat.

CC      ?= cc
ifeq ($(origin CC),default)
CC      := gcc
endif
CFLAGS  ?= -O2
WARN    := -std=c11 -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes
PREFIX  ?= /usr/local
BUILD   ?= build

ifeq ($(OS),Windows_NT)
EXE     := .exe
LIBS    := -lws2_32 -liphlpapi
SHELL   := cmd.exe
MKDIR    = if not exist "$(subst /,\,$1)" mkdir "$(subst /,\,$1)"
RMTREE   = if exist "$(subst /,\,$1)" rmdir /s /q "$(subst /,\,$1)"
RUNTEST  = $(subst /,\,$1)
else
EXE     :=
LIBS    :=
MKDIR    = mkdir -p $1
RMTREE   = rm -rf $1
RUNTEST  = ./$1
endif

SRC     := $(wildcard src/*.c)
OBJ     := $(SRC:src/%.c=$(BUILD)/%.o)
LIBOBJ  := $(filter-out $(BUILD)/main.o,$(OBJ))
TESTS   := $(patsubst tests/%.c,%,$(wildcard tests/test_*.c))
BIN     := cludo$(EXE)

all: $(BIN)

$(BIN): $(OBJ)
	$(CC) $(CFLAGS) -o $@ $(OBJ) $(LDFLAGS) $(LIBS)

$(BUILD)/%.o: src/%.c | $(BUILD)
	$(CC) $(WARN) $(CFLAGS) -MMD -MP -c -o $@ $<

$(BUILD):
	$(call MKDIR,$(BUILD))

$(BUILD)/test_%$(EXE): tests/test_%.c tests/check.h $(LIBOBJ)
	$(CC) $(WARN) $(CFLAGS) -MMD -MP -MF $(BUILD)/test_$*.d -o $@ $< $(LIBOBJ) $(LDFLAGS) $(LIBS)

test: $(TESTS:%=run-%)

# This one plays the real program.
run-test_e2e: $(BIN)

run-%: $(BUILD)/%$(EXE)
	$(call RUNTEST,$<)

debug:
	$(MAKE) BUILD=build/debug CFLAGS="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer" all test

install: $(BIN)
	install -d $(DESTDIR)$(PREFIX)/bin
	install -m 755 $(BIN) $(DESTDIR)$(PREFIX)/bin/$(BIN)

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/$(BIN)

clean:
	$(call RMTREE,build)
ifeq ($(OS),Windows_NT)
	if exist $(BIN) del $(BIN)
else
	rm -f $(BIN)
endif

.PHONY: all test debug install uninstall clean
.SECONDARY:

-include $(OBJ:.o=.d) $(TESTS:%=$(BUILD)/%.d)
