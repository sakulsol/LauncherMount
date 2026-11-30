/* LauncherMount - pantalla principal: diseños Órbita, Editorial y Constelación */
#pragma once
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include "theme.h"
#include "library.h"

#define UI_W 1280
#define UI_H 720

typedef struct {
  TTF_Font *tiny;    /* 12 px */
  TTF_Font *small;   /* 14 px */
  TTF_Font *body;    /* 16 px */
  TTF_Font *clock;   /* 28 px */
  TTF_Font *title;   /* 34 px */
  TTF_Font *serif_big;  /* 170 px, número del Editorial */
  TTF_Font *serif;      /* 58 px */
  TTF_Font *serif_mid;  /* 32 px */
  TTF_Font *hero;       /* 52 px, título del diseño Clásico */
} fonts_t;

/* Botones del mando que se dibujan y animan */
enum { BTN_X, BTN_SQ, BTN_TRI, BTN_OPT, BTN_CIR, BTN_L1, BTN_R1, BTN_COUNT };

/* Estado de las animaciones */
typedef struct {
  float scroll;            /* posición de la órbita (en elementos), persigue a sel */
  int   shown;             /* elemento cuyo estuche y disco se ven ahora */
  float disc;              /* 0 = disco dentro del estuche, 1 = fuera */
  int   closing;           /* 1 mientras el disco entra para cambiar de juego */
  float spin;              /* giro del disco, en grados */
  float press[BTN_COUNT];  /* 1 al pulsar un botón, baja a 0 */
  float idle;              /* segundos sin tocar el mando */
  float demo;              /* reloj del ciclo automático de botones */
} anim_t;

#define OPT_MAX 24
typedef struct { const char *label; char value[48]; } opt_row_t;

/* Lo que se ve en pantalla */
typedef struct {
  game_t   **items;        /* elementos de la pestaña actual */
  int        count;
  int        sel;
  int        tab;          /* CAT_GAME, CAT_APP, CAT_HOMEBREW, CAT_SYSTEM */
  int        tab_counts[CAT_COUNT];
  int        opts_open;
  int        opts_cur;
  opt_row_t  opts[OPT_MAX];
  int        opts_n;
  const char *opts_title;  /* NULL = "Opciones" */
  char       folder[24];   /* carpeta abierta en el diseño Clásico */
  int        hide_tabs, hide_pad, hide_btns;  /* 0.81: hide_btns, botones del Clásico */   /* 0.69: ocultar la barra de pestañas / la guía del mando */
  Uint32     tabs_flash;   /* con las pestañas ocultas, se ven hasta este SDL_GetTicks() */
  float      exit_hold;    /* segundos con L2+R2 pulsados (sale al llegar a 1) */
  const char *status;
  char       ip[32];
  char       free_space[32];
} view_t;

int  ui_fonts_open(fonts_t *f, const theme_t *t);
void ui_fonts_close(fonts_t *f);

void ui_anim_init(anim_t *a, int sel);
void ui_anim_update(anim_t *a, int sel, float dt);
void ui_anim_press(anim_t *a, int btn);

void ui_draw(SDL_Renderer *r, const theme_t *t, const fonts_t *f,
             const view_t *v, const anim_t *a);
/* Pantalla de carga */
void ui_draw_loading(SDL_Renderer *r, const theme_t *t, const fonts_t *f, const char *msg);
