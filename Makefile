# Aurora Launcher
# Requiere ps5-payload-sdk y los ports de SDL2, SDL2_ttf y SDL2_image para el SDK.

PS5_HOST ?= ps5
PS5_PORT ?= 9021

ifdef PS5_PAYLOAD_SDK
    include $(PS5_PAYLOAD_SDK)/toolchain/prospero.mk
else
    $(error PS5_PAYLOAD_SDK no está definido)
endif

PKGCONF := $(PS5_PAYLOAD_SDK)/bin/prospero-pkg-config

OUT       := build
APPDIR    := $(OUT)/Aurora
UI_BIN    := $(APPDIR)/aurora.elf
AGENT_BIN := $(OUT)/aurora-agent.elf

UI_SRCS := src/main.c src/ui.c src/gfx.c src/library.c src/theme.c src/launch.c src/bg.c src/sound.c

CFLAGS    := -O2 -Wall -Isrc
UI_CFLAGS := $(CFLAGS) $(shell $(PKGCONF) --cflags sdl2 SDL2_ttf SDL2_image SDL2_mixer libavformat)
UI_LIBS   := $(shell $(PKGCONF) --static --libs SDL2_mixer sdl2 SDL2_ttf SDL2_image) -lvorbisfile -lvorbis -logg -lmpg123 \
             $(shell $(PKGCONF) --static --libs libavformat libavcodec libswscale libavutil) -lm
AGENT_LIBS := -lkernel_sys -lSceSystemService -lSceUserService

all: $(UI_BIN) $(AGENT_BIN) package

$(UI_BIN): $(UI_SRCS) | $(APPDIR)
	$(CC) $(UI_CFLAGS) -o $@ $(UI_SRCS) $(UI_LIBS)

$(AGENT_BIN): agent/agent.c | $(OUT)
	$(CC) $(CFLAGS) -o $@ $< $(AGENT_LIBS)

# Carpeta lista para copiar a /data/homebrew/Aurora en la consola
package: $(UI_BIN)
	cp -r homebrew/Aurora/. $(APPDIR)/
	cp theme.ini $(APPDIR)/theme.ini

$(OUT) $(APPDIR):
	mkdir -p $@

# Envía el agente al ELF loader de la consola
agent-test: $(AGENT_BIN)
	$(PS5_DEPLOY) -h $(PS5_HOST) -p $(PS5_PORT) $<

clean:
	rm -rf $(OUT)

.PHONY: all package agent-test clean
