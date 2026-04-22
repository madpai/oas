# OpenArena Sandbox — Makefile
# ================================
# Usage:
#   make                    # native build (Linux/macOS), with enet if available
#   make NONET=1            # build without networking (local-only, no enet needed)
#   make PLATFORM=windows   # cross-compile with mingw-w64
#   make PLATFORM=web       # Emscripten (requires emsdk sourced)
#   make clean
#   make run

PLATFORM ?= native
NONET    ?= 0

TARGET   := oas
SRCDIR   := src
SRC      := $(wildcard $(SRCDIR)/*.c)
OBJ      := $(SRC:.c=.o)

CFLAGS   := -std=c99 -Wall -Wextra -Wno-unused-parameter -Wno-unused-function \
            -Wno-missing-field-initializers -O2 -I$(SRCDIR)
LDFLAGS  :=
LIBS     :=

# ---- Lua 5.4 scripting: enable if available ----
ifeq ($(PLATFORM),native)
  HAS_LUA := $(shell pkg-config --exists lua5.4 2>/dev/null && echo yes)
  ifeq ($(HAS_LUA),yes)
    CFLAGS += -DOAS_WITH_LUA=1 $(shell pkg-config --cflags lua5.4)
    LIBS   += $(shell pkg-config --libs lua5.4)
    $(info [oas] Lua 5.4 found — scripting enabled)
  else
    $(info [oas] lua5.4 not found — scripting disabled. Install liblua5.4-dev.)
  endif
endif

# ---- Networking: enable enet if available unless NONET=1 ----
ifeq ($(NONET),0)
  ifeq ($(PLATFORM),native)
    HAS_ENET := $(shell pkg-config --exists libenet 2>/dev/null && echo yes)
    ifneq ($(HAS_ENET),yes)
      HAS_ENET := $(shell test -f /usr/include/enet/enet.h -o -f /usr/local/include/enet/enet.h && echo yes)
    endif
    ifeq ($(HAS_ENET),yes)
      CFLAGS += -DOAS_WITH_ENET=1
      LIBS   += -lenet
    else
      $(info [oas] enet not found — building without networking. Install libenet-dev / enet.)
    endif
  endif
  ifeq ($(PLATFORM),windows)
    CFLAGS += -DOAS_WITH_ENET=1
    LIBS   += -lenet -lws2_32
  endif
else
  $(info [oas] NONET=1 — networking disabled)
endif

# ---- Platform-specific linking ----
ifeq ($(PLATFORM),native)
  LIBS += -lraylib -lm -lpthread
  UNAME := $(shell uname -s)
  ifeq ($(UNAME),Linux)
    LIBS += -ldl -lrt -lX11
  endif
  ifeq ($(UNAME),Darwin)
    LIBS += -framework IOKit -framework Cocoa -framework OpenGL
  endif
endif

ifeq ($(PLATFORM),windows)
  CC       := x86_64-w64-mingw32-gcc
  TARGET   := oas.exe
  CFLAGS   += -DPLATFORM_DESKTOP
  # -mwindows hides the console. Remove if you want a log console.
  # --allow-multiple-definition: raylib re-defines PlaySound (from winmm).
  # With raylib listed first and this flag, raylib's version wins.
  LDFLAGS  += -static-libgcc -Wl,--allow-multiple-definition
  LIBS     += -lraylib -lopengl32 -lgdi32 -lwinmm
  # enet already listed above with its windows deps
endif

ifeq ($(PLATFORM),web)
  CC       := emcc
  TARGET   := oas.html
  CFLAGS   += -Os -DPLATFORM_WEB
  LDFLAGS  += -s USE_GLFW=3 -s ASYNCIFY -s TOTAL_MEMORY=67108864 \
              --preload-file assets
  # Web build: no enet, uses emscripten's websockets via a separate shim (future work)
  LIBS     := -lraylib
  CFLAGS   := $(filter-out -DOAS_WITH_ENET=1,$(CFLAGS))
endif

$(TARGET): $(OBJ)
	$(CC) $(OBJ) -o $@ $(LDFLAGS) $(LIBS)
	@echo ""
	@echo "[oas] built $(TARGET)"
	@echo "[oas] run: ./$(TARGET)"

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJ) oas oas.exe oas.html oas.js oas.wasm oas.data

run: $(TARGET)
	./$(TARGET)

.PHONY: clean run
