/* LauncherMount - biblioteca de juegos instalados */
#pragma once
#include <SDL2/SDL.h>

#define LIB_MAX 256

enum { CAT_GAME, CAT_APP, CAT_HOMEBREW, CAT_SYSTEM, CAT_COUNT };

typedef struct {
  char title_id[16];     /* p. ej. PPSA01234 o CUSA01234 */
  char name[128];
  SDL_Texture *icon;     /* icon0.png tal cual */
  SDL_Texture *round;    /* icon0 recortado en círculo (planetas de la órbita) */
  SDL_Texture *disc;     /* disco generado con la imagen del juego */
  SDL_Texture *art;      /* pic0/pic1 (fondo); se carga solo para el juego visible */
  SDL_Texture *art_blur; /* el mismo arte desenfocado, para las ventanas de cristal */
  int  art_lum;          /* luminosidad media del arte (0-255), -1 si no se conoce */
  char art_path[256];    /* ruta de pic0/pic1, vacía si no hay */
  SDL_Texture *tile;     /* icono grande con esquinas redondeadas (apps y homebrew) */
  SDL_Texture *cover;    /* /data/launchermount/covers/<ID>.png|jpg, puede ser NULL */
  SDL_Texture *logo;     /* /data/launchermount/logos/<ID>.png (logo oficial), puede ser NULL */
  int  category;         /* CAT_GAME, CAT_APP, CAT_HOMEBREW o CAT_SYSTEM */
  int  fav;              /* marcado como favorito */
  char version[16];      /* contentVersion de param.json */
  char uri[256];         /* deeplinkUri de param.json: la app es una web y se abre en el navegador */
  char folder[24];       /* carpeta del diseño Clásico ("" = ninguna) */
  int  is_folder;        /* entrada que representa una carpeta */
  int  members;          /* juegos dentro (solo carpetas) */
  SDL_Texture *mini[4];  /* iconos de muestra (solo carpetas; no se liberan) */
} game_t;

/* Recorre /user/appmeta y carga nombre e imágenes. Devuelve nº de juegos. */
int  library_scan(SDL_Renderer *r, game_t *out, int max);
void library_free(game_t *games, int count);
/* Fondo del juego visible: lo carga en segundo plano (con caché) y hace el
 * fundido. Llamar cada fotograma con el juego que se está mostrando. */
void library_bg_update(SDL_Renderer *r, game_t *g, float dt);
void library_bg_forget(void);
SDL_Texture *library_bg_art(void);      /* fondo actual, o NULL */
SDL_Texture *library_bg_prev(void);     /* fondo anterior durante el fundido */
SDL_Texture *library_bg_blur(void);     /* fondo actual desenfocado */
float        library_bg_fade(void);     /* 0..1 progreso del fundido */
SDL_Texture *library_art_of(const game_t *g);

/* Favoritos en /data/launchermount/favorites.txt (un TITLE ID por línea). */
void library_load_favorites(game_t *games, int count);
void library_save_favorites(const game_t *games, int count);
