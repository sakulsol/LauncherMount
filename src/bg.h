/* LauncherMount - fondos de pantalla (arte del juego, animados de serie,
 * imágenes y vídeos/GIF propios de /data/launchermount/wallpapers). */
#pragma once
#include <SDL2/SDL.h>

enum { BG_ART, BG_LIVE, BG_IMAGE, BG_MOTION, BG_MODES };

void        bg_scan(void);                       /* relee /data/launchermount/wallpapers */
int         bg_count(int mode);                  /* cuántos hay de ese tipo */
const char *bg_name(int mode, int index);
void        bg_select(SDL_Renderer *r, int mode, int index);
int         bg_draw(SDL_Renderer *r, float dt);  /* 1 si ha dibujado un fondo propio */
void        bg_shutdown(void);
