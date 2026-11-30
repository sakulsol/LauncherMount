#!/usr/bin/env bash
# LauncherMount: crea LauncherMount.ffpkg (app LMNT00002 para kraken-mount / ShadowMount+).
#
# Desde la 0.60 el ffpkg ES LauncherMount: la interfaz (src/, SDL2) corre dentro de la
# app, sin websrv ni "Homebrew Launcher". Lleva también el agente (assets/lm-agent.elf):
# si no está en marcha, la app lo carga por el cargador de ELF (127.0.0.1:9021).
#
# Herramientas (fuera del repo):
#   KIT     ps5-homebrew-ui (third_party de Alembic): enlace nativo (app_crt, ps5-pie.ld)
#   NTOOL   ps5-native-tool (link y firma fSELF)
#   LIBC    libc.prx del KIT
#   SDK     ps5-payload-sdk v0.42 (stubs de las librerías del sistema)
#   ALEMBIC Alembic CLI (carpeta -> .ffpkg)
#   /opt/ps5-payload-sdk con los ports de SDL2 (target/user/homebrew) y para lm-agent.elf
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); repo="$here/.."
: "${KIT:?}" "${NTOOL:?}" "${LIBC:?}" "${SDK:?}" "${ALEMBIC:?}"
ver=${VERSION:-0.85}
work="$repo/build/ffpkg"; app="$work/LMNT00002"; rm -rf "$work"; mkdir -p "$app"/{sce_sys,sce_module,assets}

# 1. agente (payload) y, para el instalador opcional, el resto
PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk make -C "$repo" build/lm-agent.elf setup VERSION="$ver"
cp "$repo/build/lm-agent.elf" "$app/assets/lm-agent.elf"

# 2. eboot: LauncherMount entero
VERSION="$ver" bash "$here/native/link.sh" "$app/eboot.bin"

# 3. fuentes, tema de serie, metadatos
cp -r "$repo/homebrew/LauncherMount/assets/." "$app/assets/"
cp "$repo/theme.ini" "$app/theme.ini"
sed "s/\"contentVersion\": \"[0-9.]*\"/\"contentVersion\": \"$(printf '%02d.%03d.000' ${ver%%.*} $((10#${ver#*.})))\"/" "$here/param.json" > "$app/sce_sys/param.json"
cp "$repo/setup/tile-icon0.png" "$app/sce_sys/icon0.png"
# fondo del icono en el inicio: pic0.png/pic1.png (1920x1080) y pic0.dds (3840x2160 BC7,
# el que usa el inicio). (La 0.62 no arrancaba por el título LMNT00001, no por esto.)
cp "$repo/setup/pic1.png" "$app/sce_sys/pic0.png"
cp "$repo/setup/pic1.png" "$app/sce_sys/pic1.png"
cp "$repo/setup/pic0.dds" "$app/sce_sys/pic0.dds"
cp "$LIBC" "$app/sce_module/libc.prx"
chmod -R 0777 "$app"

# 4. imagen UFS2
"$ALEMBIC" convert "$app" "$repo/build/LauncherMount-$ver.ffpkg" --overwrite
echo "OK: build/LauncherMount-$ver.ffpkg"
