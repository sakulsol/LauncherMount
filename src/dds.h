#pragma once
#include <SDL2/SDL.h>
/* Carga un .dds (BC1/BC2/BC3/BC7 o BGRA/RGBA) reducido a lo sumo a maxw de ancho. */
SDL_Surface *dds_load_scaled(const char *path, int maxw);
