# LauncherMount
# Requiere ps5-payload-sdk y los ports de SDL2, SDL2_ttf y SDL2_image para el SDK.
#   make build/lm-agent.elf   agente (payload)
#   pkg/build-ffpkg.sh        LauncherMount-x.xx.ffpkg: la app nativa LMNT00002 (ver README)
# El resto (launchermount.elf con websrv, lm-setup.elf) es el camino anterior a la 0.63.

PS5_HOST ?= ps5
PS5_PORT ?= 9021

ifdef PS5_PAYLOAD_SDK
    include $(PS5_PAYLOAD_SDK)/toolchain/prospero.mk
else
    $(error PS5_PAYLOAD_SDK no está definido)
endif

PKGCONF := $(PS5_PAYLOAD_SDK)/bin/prospero-pkg-config

OUT       := build
APPDIR    := $(OUT)/LauncherMount
UI_BIN    := $(APPDIR)/launchermount.elf
AGENT_BIN := $(OUT)/lm-agent.elf
SETUP_BIN := $(OUT)/setup/lm-setup.elf
VERSION   ?= 0.90

UI_SRCS := src/main.c src/ui.c src/gfx.c src/library.c src/theme.c src/launch.c src/bg.c src/sound.c src/at9dec.c src/dds.c \
           $(wildcard src/atrac9/*.c)

CFLAGS    := -O2 -Wall -Isrc -Isrc/atrac9
UI_CFLAGS := $(CFLAGS) $(shell $(PKGCONF) --cflags sdl2 SDL2_ttf SDL2_image SDL2_mixer libavformat)
UI_LIBS   := $(shell $(PKGCONF) --static --libs SDL2_mixer sdl2 SDL2_ttf SDL2_image) -lvorbisfile -lvorbis -logg -lmpg123 \
             $(shell $(PKGCONF) --static --libs libavformat libavcodec libswscale libavutil) -lm
AGENT_LIBS := -lkernel_sys -lSceSystemService -lSceUserService

all: $(UI_BIN) $(AGENT_BIN) package

$(UI_BIN): $(UI_SRCS) | $(APPDIR)
	$(CC) $(UI_CFLAGS) -o $@ $(UI_SRCS) $(UI_LIBS)

$(AGENT_BIN): agent/agent.c agent/pt.c agent/elfldr.c | $(OUT)
	$(CC) $(CFLAGS) -o $@ agent/agent.c agent/pt.c agent/elfldr.c $(AGENT_LIBS)

# Instalador para el PKG: lleva dentro la interfaz (sin símbolos) y el agente.
$(OUT)/setup/blob.bin: $(UI_BIN) $(AGENT_BIN) setup/pack.py setup/tile-param.json setup/tile-icon0.png
	mkdir -p $(OUT)/setup
	cp $(UI_BIN) $(OUT)/setup/lm-strip.elf
	$(PS5_PAYLOAD_SDK)/bin/llvm-strip $(OUT)/setup/lm-strip.elf
	python3 setup/pack.py $(VERSION) $(OUT)/setup/lm-strip.elf $(AGENT_BIN) $@

$(SETUP_BIN): setup/lm-setup.c $(OUT)/setup/blob.bin
	$(CC) $(CFLAGS) -DBLOB='"$(OUT)/setup/blob.bin"' -o $@ $< $(AGENT_LIBS) -lSceAppInstUtil

setup: $(SETUP_BIN)

# Carpeta lista para copiar a /data/homebrew/LauncherMount en la consola
package: $(UI_BIN)
	cp -r homebrew/LauncherMount/. $(APPDIR)/
	cp theme.ini $(APPDIR)/theme.ini

$(OUT) $(APPDIR):
	mkdir -p $@

# Envía el agente al ELF loader de la consola
agent-test: $(AGENT_BIN)
	$(PS5_DEPLOY) -h $(PS5_HOST) -p $(PS5_PORT) $<

clean:
	rm -rf $(OUT)

.PHONY: all package agent-test clean setup
