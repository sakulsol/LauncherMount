/* LauncherMount - tema visual (colores y tamaños leídos de un .ini) */
#pragma once
#include <SDL2/SDL.h>

typedef struct {
  SDL_Color bg;          /* fondo */
  SDL_Color line;        /* elipses de la órbita y bordes */
  SDL_Color text;
  SDL_Color text_dim;
  SDL_Color accent;      /* anillo del seleccionado, brillo del estuche, botón Jugar */
  int art_alpha;         /* opacidad del arte del juego de fondo (0 = sin arte) */
  int case_mode;         /* estuche: 0 automático, 1 azul, 2 negro */
  int glass_blur;        /* 1 = fondo desenfocado detrás del cristal, 0 = transparente */
  int glass_style;       /* 0.69: 0-2 cristal, 3 sólido, 4 carbono, 5 metal, 6 neón, 7 holográfico, 8 CRT */
  int glass_tint;        /* oscurecido de las ventanas de cristal (0 = transparente, 255 = opaco) */
  int orbit_count;       /* juegos visibles en la órbita */
  int planet_min;        /* tamaño del juego más lejano */
  int planet_max;        /* tamaño del juego de delante */
  int disc_out;          /* cuánto asoma el disco por la derecha del estuche */
  char font[256];        /* ruta a un .ttf */
  char font_bold[256];
  char font_serif[256];  /* títulos del diseño Editorial */
  int layout;
  int bg_mode;
  float font_scale;      /* tamaño del texto: 0.88 / 1 / 1.15 */
  int font_synth_bold;   /* la fuente no tiene negrita propia: se simula */           /* 0 arte del juego, 1 animado, 2 imagen, 3 vídeo/GIF (bg.h) */            /* 0 Órbita, 1 Editorial, 2 Constelación (desde Opciones) */
} theme_t;

void theme_defaults(theme_t *t);
/* Devuelve 0 si ha leído el fichero; los valores ausentes conservan su valor. */
int  theme_load(theme_t *t, const char *path);
