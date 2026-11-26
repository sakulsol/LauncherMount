# LauncherMount

**Aurora** es un launcher propio para PS5 con jailbreak: una pantalla de inicio
nueva, a pantalla completa, para abrir tus juegos, apps y homebrew. Está hecho en
C con SDL2 sobre [`ps5-payload-sdk`](https://github.com/ps5-payload-dev/sdk).
**LauncherMount** es el nombre del icono que lo abre desde el menú de la consola.

| Órbita | Editorial |
|---|---|
| ![Órbita](docs/orbita.png) | ![Editorial](docs/editorial.png) |
| **Constelación** | **Sistema solar** |
| ![Constelación](docs/constelacion.png) | ![Sistema solar](docs/sistema-solar.png) |
| **Clásico con carpetas** | |
| ![Clásico](docs/clasico.png) | |

*(Capturas con datos de prueba.)*

## Qué tiene

- **Cinco diseños**, a elegir en OPTIONS → Diseño:
  - **Órbita**: los juegos giran en un anillo y en el centro está la carátula en
    su estuche, con el disco asomando y girando.
  - **Editorial**: como la portada de una revista, con número grande, titular en
    serif e índice.
  - **Constelación**: la biblioteca como un mapa de estrellas que recorre la cámara.
  - **Sistema solar**: el elegido es el sol; el resto, planetas en sus órbitas.
  - **Clásico**: fila de iconos al estilo de un menú de consola, con **carpetas**.
- Pestañas **Juegos / Apps / Homebrew / Sistema** (L1 / R1).
- Carátulas y logos oficiales, fondo del juego con fundido y caché.
- Ventanas de **cristal líquido**, mando animado con la leyenda de botones.
- Favoritos (□), carpetas (OPTIONS → Mover a carpeta), ordenación y colores.
- **Salir**: mantener **L2 + R2** un segundo (○ es «Atrás», para no salir sin querer).
- **Icono LauncherMount** en el menú de la PS5 y apertura automática al arrancar.

## Instalación

Necesitas una PS5 con jailbreak, FTP (puerto 2121) y
[websrv](https://github.com/ps5-payload-dev/websrv) cargado: websrv es quien da
pantalla a las apps SDL2.

1. Descarga el `.zip` de la última [release](../../releases).
2. Copia por FTP:
   - la carpeta `Aurora` a `/data/homebrew/Aurora`;
   - `AURA00001/eboot.bin` a `/system_ex/app/AURA00001/eboot.bin`
     (antes, comando FTP `MTRW` para poder escribir en `/system_ex`);
   - `AURA00001/sce_sys/param.json` e `icon0.png` a `/user/app/AURA00001/sce_sys/`;
   - `aurora-agent.elf` donde lo cargue tu Payload Manager en cada jailbreak.
3. Carga `aurora-agent.elf` (o reinicia el jailbreak). Al arrancar, el agente
   registra el icono **LauncherMount** en el menú.
4. Abre **LauncherMount**. También puedes abrir Aurora desde la lista de websrv.

## Cómo funciona

```
 Icono LauncherMount ──▶ eboot mínimo (espera)          aurora.elf (interfaz SDL2)
                              │                               │
                              ▼                               │ /data/aurora/launch.req
                     aurora-agent.elf  ◀──────────────────────┘
                     · cierra el eboot y abre Aurora a través de websrv
                     · abre el juego elegido / vuelve al inicio
                     · registra el icono y abre Aurora al arrancar
```

- `src/`: la interfaz (diseños, cristal, mando, carpetas, opciones).
- `agent/`: el agente en segundo plano.
- `tools/door/`: el eboot del icono LauncherMount y sus `param.json`.
- `homebrew/Aurora/`: lo que va en `/data/homebrew/Aurora` (entrada de websrv,
  icono y fuentes).

## Compilar

En Linux (o WSL), con `ps5-payload-sdk` y sus ports de SDL2, SDL2_ttf y SDL2_image:

```sh
export PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
make
```

Sale todo en `build/`.

## Créditos y licencia

- La secuencia de lanzamiento del agente sigue la de
  [websrv](https://github.com/ps5-payload-dev/websrv), y el eboot del icono,
  `make_fself.py` y su instalación vienen del ejemplo `install_app` de
  [ps5-payload-sdk](https://github.com/ps5-payload-dev/sdk), ambos de
  John Törnblom (GPL-3.0).
- Fuentes: Inter, Space Grotesk e Instrument Serif (SIL Open Font License,
  licencias en `homebrew/Aurora/assets`).
- Aurora se distribuye bajo **GPL-3.0** (ver `LICENSE`).

Proyecto sin relación con Sony Interactive Entertainment.
