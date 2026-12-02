# LauncherMount

Launcher alternativo para PS5 con jailbreak: muestra tus juegos, apps y homebrew en ocho diseños (**Órbita**, **Editorial**, **Constelación**, **Sistema solar**, **Clásico**, **Clásico vertical**, **Rueda** y **Revelado**) y los abre sin pasar por el menú de la consola. Al cerrar un juego, vuelves a LauncherMount.

Desde la **0.63** LauncherMount es una **app nativa** (LMNT00002) dentro de su propio `.ffpkg`: no necesita websrv ni el navegador, y no crea el "Homebrew Launcher" en el inicio.

Probado en una PS5 con firmware **13.60**.

![El icono de LauncherMount en el inicio de la PS5](docs/inicio.jpg)

## Capturas

| | |
|---|---|
| ![Órbita](docs/orbita.jpg) | ![Sistema solar](docs/sistema-solar.jpg) |
| **Órbita** | **Sistema solar** |
| ![Editorial](docs/editorial.jpg) | ![Constelación](docs/constelacion.jpg) |
| **Editorial** | **Constelación** |
| ![Clásico](docs/clasico.jpg) | ![Opciones](docs/opciones.jpg) |
| **Clásico** | **Opciones** |

*Las capturas son de la 0.67; los diseños Clásico vertical, Rueda y Revelado llegaron después.*

## Qué hace

- **Icono propio en el inicio**, con su fondo. Al pulsarlo se abre LauncherMount.
- **Juegos y apps sin pasar por el menú de la PS5**: el juego sustituye a LauncherMount directamente.
- **Vuelta automática** a LauncherMount al cerrar un juego.
- **Arranque automático** opcional tras el jailbreak.
- **Ocho diseños**, carpetas, temas (`theme.ini`), sonidos y tipos de letra:
  - **Clásico vertical**: lista en columna; el elegido se estira hacia la derecha y muestra el arte del juego.
  - **Rueda**: carrusel lateral de títulos (estilo HyperSpin/Batocera) con los datos del juego en una ventana de cristal.
  - **Revelado**: las carátulas cuelgan como fotos en una cuerda de cuarto oscuro; solo la del centro queda bajo el haz de luz.
- **Fondos, música y tipos de letra propios**.
- **Música de cada juego** al ponerse encima (su `snd0.at9`, como en el menú de la PS5), con fundido; los que no la traen suenan con un fondo ambiental o con tu `sounds/juego.ogg`.
- **Fondos `.dds`** (BC7/BC1/BC3) para títulos que no traen PNG, como ProsperoEden.
- **Volumen con barra gráfica** en Opciones.
- **16 colores de acento**, 13 colores de texto y 9 acabados de ventana (cristal, metal cepillado y otros).
- **Ocultar** la barra de pestañas, la guía del mando y los botones del Clásico.

## Requisitos

- PS5 con jailbreak y **kstuff** (fSELF).
- **kraken-mount** o **ShadowMount+**, que montan el `.ffpkg` y crean el icono.
- Cargador de ELF en el puerto **9021** (el del jailbreak o Payload Manager): la app lo usa para cargar su agente.

## Instalación

1. Descarga de la [última versión](../../releases/latest) `LauncherMount-x.xx.ffpkg`.
2. Cópialo a **`/data/homebrew/`** (o a la carpeta de juegos que escanee tu montador) por FTP o USB.
3. En kraken-mount pulsa **Volver a cargar** (ShadowMount+ lo detecta solo). Aparece el icono **LauncherMount**.
4. Ábrelo. La primera vez carga él mismo su agente (`lm-agent.elf`, que va dentro del `.ffpkg`).

### Arranque automático (opcional)

Para que LauncherMount se abra solo después del jailbreak:

1. Copia `lm-agent.elf` (de la release) a Payload Manager como payload local, en `/data/pldmgr/payloads/local/launchermount-agent/`.
2. Añádelo **el último** al autoload de Payload Manager (`local/launchermount-agent`).
3. En LauncherMount: **Options → Abrir al arrancar → Sí**.

El agente espera a que kraken-mount haya montado la imagen y entonces abre LauncherMount (unos segundos tras terminar el autoload).

### Actualizar

Copia el `.ffpkg` nuevo **con su nombre de versión** (`LauncherMount-0.90.ffpkg`) y **borra el anterior**: con el mismo nombre, kraken-mount sigue usando la imagen ya montada. Después, **Volver a cargar**.

**Desde la 0.62 o anteriores:** borra `LauncherMount.ffpkg` y quita el icono viejo (LMNT00001) en kraken-mount. websrv y `/data/homebrew/LauncherMount` ya no hacen falta para LauncherMount. Si tenías `aurora-agent` o una versión vieja de `launchermount-agent` en el autoload, sustitúyela por el `lm-agent.elf` nuevo.

## Uso

| Botón | Acción |
|---|---|
| Cruceta / stick | Girar / moverse |
| ✕ | Abrir |
| ○ | Salir de carpeta / volver al menú PS5 |
| □ | Favorito |
| △ | Recargar tema |
| L1 / R1 | Cambiar de pestaña |
| Options | Opciones (diseño, tema, fondo, sonido, arranque…) |
| L2 + R2 (1 s) | Cerrar LauncherMount |

## Personalizar

Todo en **`/data/launchermount/`** (detalle en la presentación PDF, `docs/LauncherMount-presentacion.pdf`):

- `theme.ini`: colores y tipografía.
- `folders.txt`: carpetas.
- `covers/<TITLEID>.png` y `logos/<TITLEID>.png`: carátulas y logos.
- `wallpapers/`, `music/`, `fonts/`, `sounds/`: fondos, música, tipos de letra y sonidos propios (el agente lista estas carpetas para la app).
- `sounds/juego.ogg` (o `.mp3`, `.wav`, `.flac`): sonido para los juegos sin música propia.
- `info/<TITLEID>.txt`: texto breve del juego que muestra el diseño Rueda (si no existe, no se muestra la ventana).
- `debug`: si existe (vacío), la app escribe `launchermount.log` paso a paso.

**Aún no en la app nativa:** fondos animados en vídeo o GIF.

## Cómo funciona

- `src/`: la interfaz (SDL2). Con `-DLM_NATIVE` se compila como app nativa (`pkg/native/link.sh`).
- `pkg/native/`: arranque y compatibilidad de la app nativa (montón propio, `opendir`, `SDL_RWFromFile`, `setjmp`… que una app no puede usar del sistema).
- `agent/agent.c`: agente residente (payload). Lanza los juegos, vuelve a LauncherMount al cerrarlos, abre LauncherMount al arrancar y copia a `/data/launchermount/mirror` lo que la app no puede leer (iconos y datos de `/user/app` y `/user/appmeta`).
- `pkg/build-ffpkg.sh`: crea el `.ffpkg` (app LMNT00002 con la interfaz, el agente y el fondo del icono).

### Compilar

- Agente: `make build/lm-agent.elf` con `PS5_PAYLOAD_SDK` (ps5-payload-sdk) definido.
- `.ffpkg`: `pkg/build-ffpkg.sh`, con:
  - `KIT`: ps5-homebrew-ui (enlace nativo; viene en `third_party/ps5-homebrew-ui` de Alembic).
  - `NTOOL`: ps5-native-tool.
  - `LIBC`: el `libc.prx` del kit.
  - `SDK`: stubs del ps5-payload-sdk.
  - `ALEMBIC`: Alembic (carpeta → `.ffpkg`).
  - Los ports de SDL2 en `/opt/ps5-payload-sdk`.

## Licencia

GPL-3.0. `agent/pt.c` y `agent/elfldr.c` proceden de [websrv](https://github.com/ps5-payload-dev/websrv) (John Törnblom, GPL-3.0). `pkg/native/app_heap.c` y `runtime_shims.c` proceden de ps5-homebrew-ui (BlackBearReloaded, GPL-3.0). Tipos de letra con licencia OFL (archivos junto a cada fuente). `src/atrac9/` es [LibAtrac9](https://github.com/Thealexbarney/LibAtrac9) (Alex Barney, MIT) y `src/bcdec.h` es [bcdec](https://github.com/iOrange/bcdec) (Sergii Kudlai, MIT).

---

**English:** LauncherMount is a launcher for jailbroken PS5 consoles (tested on 13.60) with eight layouts (including Vertical classic, Wheel and Darkroom), custom wallpapers, music and fonts, per-game music (the game's own snd0.at9) when you hover a title, and .dds backgrounds. Since 0.63 it is a native app (LMNT00002) in its own `.ffpkg`: no websrv, no browser, no "Homebrew Launcher". Copy `LauncherMount-x.xx.ffpkg` to `/data/homebrew/`, reload kraken-mount (or ShadowMount+) and open the LauncherMount icon. Games launch without the PS5 menu and return to LauncherMount when closed. For autostart after the jailbreak, add `lm-agent.elf` last to Payload Manager's autoload and turn on Options → "Abrir al arrancar".
