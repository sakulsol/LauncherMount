/* Aurora Launcher - imágenes generadas al cargar (iconos redondos, discos) */
#pragma once
#include <SDL2/SDL.h>

/* Copia escalada en formato ARGB8888. */
SDL_Surface *gfx_scaled(SDL_Surface *src, int w, int h);
/* Recorta la imagen en un círculo con borde suavizado. */
SDL_Surface *gfx_round(SDL_Surface *src, int size);
/* Escala a size x size y redondea las esquinas (radio rad), con borde suavizado. */
SDL_Surface *gfx_rounded(SDL_Surface *src, int size, int rad);
/* Dibuja un disco Blu-ray: agujero, anillo central plateado, zona impresa con
 * la imagen del juego (label, puede ser NULL) y borde irisado. */
SDL_Surface *gfx_disc(SDL_Surface *label, int size);
/* Fondo desenfocado de out_w x out_h para el efecto cristal (glass). */
SDL_Surface *gfx_blur(SDL_Surface *src, int out_w, int out_h);
/* Luminosidad media (0-255) de una superficie, muestreando una rejilla. */
int gfx_luminance(SDL_Surface *src);
