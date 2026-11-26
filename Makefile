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

UI_SRCS := src/main.c src/ui.c src/gfx.c src/library.c src/theme.c src/launch.c

CFLAGS    := -O2 -Wall -Isrc
UI_CFLAGS := $(CFLAGS) $(shell $(PKGCONF) --cflags sdl2 SDL2_ttf SDL2_image)
UI_LIBS   := $(shell $(PKGCONF) --static --libs sdl2 SDL2_ttf SDL2_image) -lm
AGENT_LIBS := -lkernel_sys -lSceSystemService -lSceUserService -lSceAppInstUtil
INSTALL_BIN := $(OUT)/aurora-install.elf
DOOR_BIN    := $(OUT)/AURA00001/eboot.bin

# eboot del icono del menú (fself), igual que samples/install_app del SDK
AUTHID   := 0x3800000000000022
AUTHINFO := 00 00 00 00 00 00 00 00 00 00 00 00 00 1C 00 40 00 FF 00 00 00 00 \
            00 80 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 80 \
            00 40 00 40 00 00 00 00 00 00 00 80 00 00 00 00 00 00 00 08 00 40 \
            FF FF 00 00 00 F0 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 \
            00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 \
            00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 \
            00 00 00 00
SDK_VER  := 0x07590001

all: $(UI_BIN) $(AGENT_BIN) $(INSTALL_BIN) $(DOOR_BIN) package

$(UI_BIN): $(UI_SRCS) | $(APPDIR)
	$(CC) $(UI_CFLAGS) -o $@ $(UI_SRCS) $(UI_LIBS)

$(AGENT_BIN): agent/agent.c | $(OUT)
	$(CC) $(CFLAGS) -o $@ $< $(AGENT_LIBS)

# Icono "AuroraMount" en el menú de la PS5: payload que lo registra y su eboot
$(INSTALL_BIN): tools/install.c | $(OUT)
	$(CC) $(CFLAGS) -o $@ $< -lSceAppInstUtil

$(OUT)/door.o: tools/door/eboot.c | $(OUT)
	$(CC) -c -Wall -o $@ $<

$(OUT)/door.elf: $(OUT)/door.o
	$(LD) --static -T tools/door/eboot.x -o $@ $<

$(DOOR_BIN): $(OUT)/door.elf
	mkdir -p $(OUT)/AURA00001/sce_sys
	python3 tools/door/make_fself.py --ptype fake --paid $(AUTHID) --auth-info "$(AUTHINFO)" \
	    --app-version $(SDK_VER) --fw-version $(SDK_VER) $< $@
	cp tools/door/AURA00001/sce_sys/* $(OUT)/AURA00001/sce_sys/
	cp homebrew/Aurora/sce_sys/icon0.png $(OUT)/AURA00001/sce_sys/icon0.png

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
