#!/usr/bin/env bash
# LauncherMount nativo: compila src/ y enlaza el eboot (PIE -> ELF de PS5 -> fSELF).
# Uso: KIT=... SDK=... NTOOL=... bash pkg/native/link.sh <salida eboot.bin>
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); repo="$here/../.."
: "${KIT:?}" "${SDK:?}" "${NTOOL:?}"
H=${HOMEBREW:-/opt/ps5-payload-sdk/target/user/homebrew}
out=$1; b="$repo/build/native"; mkdir -p "$b"
W="sh $KIT/tooling/prospero-clang18"; export PS5_PAYLOAD_SDK=$SDK PS5_CLANG=${PS5_CLANG:-$(command -v clang-18)}
CF="-std=gnu11 -O2 -Wall -ffunction-sections -fdata-sections -DLM_NATIVE -DLM_NO_VIDEO -I$repo/src -I$repo/src/atrac9 -I$H/include -I$H/include/SDL2 -I$H/include/freetype2 -D_REENTRANT -DLM_VERSION=\"${VERSION:-0}\""
objs=()
for f in "$repo"/src/*.c "$repo"/src/atrac9/*.c "$here"/compat.c "$here"/crash.c "$here"/app_heap.c "$here"/runtime_shims.c; do
  o="$b/$(basename "$f" .c).o"; $W $CF -c "$f" -o "$o"; objs+=("$o")
done
for n in app_crt app_cpp_runtime; do
  $W -std=c++20 -O2 -fno-exceptions -fno-rtti -c "$KIT/tooling/native/$n.cpp" -o "$b/$n.o"
done
WR=(--wrap=sceSystemServiceHideSplashScreen --wrap=SDL_RWFromFile)
for s in malloc calloc realloc free posix_memalign malloc_usable_size; do WR+=(--wrap=$s); done
libs=()
for l in SDL2_mixer SDL2_ttf SDL2_image webpdemux webp sharpyuv png16 freetype harfbuzz vorbisfile vorbis ogg mpg123 \
         lzma bz2 z samplerate SDL2; do
  libs+=("$H/lib/lib$l.a")
done
"$SDK/bin/prospero-lld" -T "$KIT/tooling/native/ps5-pie.ld" --eh-frame-hdr "${WR[@]}" \
  --version-script "$KIT/tooling/native/app-symbols.map" -e _start -o "$b/pie.elf" \
  "$b/app_crt.o" "$b/app_cpp_runtime.o" "${objs[@]}" --start-group "${libs[@]}" --end-group \
  --as-needed "$SDK"/target/lib/*.so
# una app no carga estas librerías: si aparecen, algo salta a la dirección 0
if readelf -d "$b/pie.elf" | grep -E 'libScePosixForWebKit|libkernel_sys|libSceKeyboard|libSceImeDialog'; then
  echo "ERROR: el eboot importa librerías que una app no carga" >&2; exit 1
fi
"$NTOOL" link --in "$b/pie.elf" --out "$b/eboot.elf" --stub-dir "$SDK/target/lib" \
  --module-sdk 0x02000009 --companion-sdk 0x08050001 --file-name eboot.elf
"$NTOOL" self --sign --in "$b/eboot.elf" --out "$out" --magic 0x1D3D154F
