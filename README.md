# LauncherMount

**Aurora** es un launcher propio para PS5 con jailbreak: una pantalla de inicio
nueva, a pantalla completa, para abrir tus juegos, apps y homebrew. Está hecho en
C con SDL2 sobre [`ps5-payload-sdk`](https://github.com/ps5-payload-dev/sdk).
**LauncherMount** es el nombre del proyecto; se abre desde el icono Homebrew Launcher de websrv.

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
- **Fondos**: el arte del juego, animados de serie (aurora boreal, estrellas) o tus
  imágenes, GIF y vídeos (`/data/aurora/wallpapers`).
- **Sonidos** de interfaz originales (Cristal, Minimal, Retro) y **música** de fondo
  (`/data/aurora/music`); efectos propios en `/data/aurora/sounds`.
- **Tipo de letra** (7 de serie o las tuyas en `/data/aurora/fonts`), tamaño y color.
- Favoritos (□), carpetas (OPTIONS → Mover a carpeta), ordenación y colores.
- **Salir**: mantener **L2 + R2** un segundo (○ es «Atrás», para no salir sin querer).
- Se abre sola tras el jailbreak, y al pulsar **Homebrew Launcher** entra directamente.

## Instalación

Necesitas una PS5 con jailbreak, FTP (puerto 2121) y
[websrv](https://github.com/ps5-payload-dev/websrv) cargado: websrv es quien da
pantalla a las apps SDL2.

1. Descarga el `.zip` de la última [release](../../releases).
2. Copia por FTP la carpeta `Aurora` a `/data/homebrew/Aurora`.
3. Añade `aurora-agent.elf` a los payloads que carga tu autoloader en cada
   jailbreak (después de websrv).
4. Abre Aurora una vez desde **Homebrew Launcher**. A partir de ahí se abre sola al
   arrancar y el icono de Homebrew Launcher entra directo en Aurora.

## Cómo funciona

```
 Homebrew Launcher (websrv) ──▶ homebrew.js ──▶ aurora.elf (interfaz SDL2)
                                                     │ /data/aurora/launch.req
                     aurora-agent.elf  ◀─────────────┘
                     · abre el juego elegido / vuelve al inicio
                     · abre Aurora al arrancar
```

- `src/`: la interfaz (diseños, cristal, fondos, sonido, carpetas, opciones).
- `agent/`: el agente en segundo plano.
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
  [websrv](https://github.com/ps5-payload-dev/websrv), de John Törnblom (GPL-3.0).
- Vídeo con FFmpeg y audio con SDL2_mixer, de los ports de ps5-payload-sdk.
- Fuentes: Inter, Space Grotesk, Instrument Serif, Sora, Outfit, Orbitron, Exo 2,
  Rajdhani, Nunito y Fraunces (SIL Open Font License, licencias en
  `homebrew/Aurora/assets`).
- Aurora se distribuye bajo **GPL-3.0** (ver `LICENSE`).

Proyecto sin relación con Sony Interactive Entertainment.
