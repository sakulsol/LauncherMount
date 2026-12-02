#include <pthread.h>
#include <signal.h>
/* LauncherMount - bucle principal
 *
 * Toda la pantalla se dibuja por software en una imagen de 1280x720 y se envía
 * entera a la GPU una vez por fotograma.
 *
 * Controles (mando vía SDL GameController; teclado entre paréntesis, para pruebas):
 *   Izquierda/Derecha, stick   girar la órbita            (flechas)
 *   L1 / R1                    cambiar de pestaña         (Q / E)
 *   X                          abrir                      (Intro)
 *   Cuadrado                   favorito                   (F)
 *   Triángulo                  recargar tema              (T)
 *   OPTIONS                    menú de Opciones           (Tab)
 *   O                          volver al inicio de PS5    (Esc)
 */
#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <SDL2/SDL_ttf.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <dirent.h>
#include <stdio.h>
#include <strings.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/statvfs.h>
#include <sys/stat.h>

#include "gfx.h"
#include "launch.h"
#include "bg.h"
#include "sound.h"
#include "library.h"
#include "theme.h"
#include "ui.h"

#define THEME_PATH    LM_DIR "/theme.ini"
#define SETTINGS_PATH LM_DIR "/settings.ini"
#define HOME_ID       "HOME"
#define RESCAN_ID     "RESCAN"

static game_t games[LIB_MAX];
static int    game_count;
static game_t *items[LIB_MAX];

/* Ajustes que se cambian desde el menú de Opciones */
/* 0.68: 16 acentos (los 4 primeros, como antes, para no cambiar ajustes guardados) */
static const SDL_Color ACCENTS[] = { {0xFF,0xB4,0x5C,0xFF}, {0x8F,0xD3,0xFF,0xFF},
                                     {0xC6,0xA8,0xFF,0xFF}, {0xF2,0xF2,0xF2,0xFF},
                                     {0xFF,0x6B,0x6B,0xFF}, {0xFF,0x8A,0x65,0xFF}, {0xFF,0x9F,0x43,0xFF}, {0xFF,0xD5,0x4F,0xFF},
                                     {0xC6,0xE8,0x6B,0xFF}, {0x5E,0xDC,0x8A,0xFF}, {0x7F,0xE7,0xC4,0xFF}, {0x4D,0xD0,0xE1,0xFF},
                                     {0x5B,0x9B,0xFF,0xFF}, {0x8C,0x9E,0xFF,0xFF}, {0xFF,0x8A,0xC8,0xFF}, {0xE5,0x7B,0xFF,0xFF} };
static const char *ACCENT_NAMES[] = { "Ámbar", "Cian", "Lila", "Blanco", "Rojo", "Coral", "Naranja", "Oro",
                                      "Lima", "Verde", "Menta", "Turquesa", "Azul", "Índigo", "Rosa", "Magenta" };
#define ACCENTS_N (int)(sizeof(ACCENTS) / sizeof(ACCENTS[0]))
static const int   ART_LEVELS[]   = { 40, 90, 0 };
static const char *ART_NAMES[]    = { "Tenue", "Visible", "No" };
static const char *BG_MODE_NAMES[] = { "Arte del juego", "Animado", "Imagen propia", "Vídeo/GIF propio" };
static const char *SFX_NAMES[]    = { "Cristal", "Minimal", "Retro", "Sin sonido" };

/* Tipos de letra de serie (todas SIL OFL, en assets/fonts) y propios de /data/launchermount/fonts */
typedef struct { const char *name, *body, *bold; int synth; } font_preset_t;
static const font_preset_t FONT_PRESETS[] = {
  { "Inter + Space Grotesk", "assets/Inter-Regular.ttf", "assets/SpaceGrotesk-Bold.ttf", 0 },
  { "Sora",     "assets/fonts/Sora.ttf",     "assets/fonts/Sora.ttf",     1 },
  { "Outfit",   "assets/fonts/Outfit.ttf",   "assets/fonts/Outfit.ttf",   1 },
  { "Orbitron", "assets/fonts/Exo2.ttf",     "assets/fonts/Orbitron.ttf", 1 },
  { "Rajdhani", "assets/fonts/Rajdhani-Regular.ttf", "assets/fonts/Rajdhani-Bold.ttf", 0 },
  { "Nunito",   "assets/fonts/Nunito.ttf",   "assets/fonts/Nunito.ttf",   1 },
  { "Fraunces", "assets/fonts/Fraunces.ttf", "assets/fonts/Fraunces.ttf", 1 },
};
#define FONT_PRESETS_N (int)(sizeof(FONT_PRESETS) / sizeof(FONT_PRESETS[0]))
#define USER_FONTS LM_DIR "/fonts"
static char user_fonts[32][96];
static int  n_user_fonts;
static const float FONT_SCALES[] = { 0.88f, 1.0f, 1.15f };
static const char *FONT_SIZE_NAMES[] = { "Pequeño", "Normal", "Grande" };
/* 0.68: 12 colores + "igual que el acento" (sigue en el 6 para no cambiar ajustes guardados) */
static const SDL_Color TEXT_COLORS[] = { {0xF4,0xEF,0xE6,0xFF}, {0xFF,0xFF,0xFF,0xFF}, {0xFF,0xC9,0x7A,0xFF},
                                         {0x9F,0xDD,0xFF,0xFF}, {0xD5,0xC2,0xFF,0xFF}, {0xA8,0xF0,0xD2,0xFF},
                                         {0,0,0,0xFF},
                                         {0xD6,0xD6,0xD6,0xFF}, {0xFF,0xE0,0x8A,0xFF}, {0xFF,0xC9,0xB0,0xFF},
                                         {0xFF,0xC2,0xDE,0xFF}, {0xB3,0xCC,0xFF,0xFF}, {0xDD,0xF2,0xA8,0xFF} };
static const char *TEXT_COLOR_NAMES[] = { "Blanco cálido", "Blanco puro", "Ámbar", "Cian", "Lila", "Verde menta",
                                          "Igual que el acento", "Gris claro", "Oro", "Melocotón", "Rosa",
                                          "Azul cielo", "Lima" };
#define TEXT_COLORS_N 13
#define TEXT_SAME_AS_ACCENT 6

static void scan_user_fonts(void) {
  DIR *d = opendir(USER_FONTS);
  struct dirent *e;
  n_user_fonts = 0;
  if (!d) return;
  while ((e = readdir(d)) && n_user_fonts < 32) {
    const char *dot = strrchr(e->d_name, '.');
    if (dot && (!strcasecmp(dot, ".ttf") || !strcasecmp(dot, ".otf")))
      snprintf(user_fonts[n_user_fonts++], 96, "%s", e->d_name);
  }
  closedir(d);
}

static int font_count(void) { return FONT_PRESETS_N + n_user_fonts; }
static const char *SORT_NAMES[]   = { "Nombre (A-Z)", "Favoritos primero" };
/* 0.69: 3 cristales + 6 texturas (estilo 3..8, ver glass() en ui.c) */
static const int   GLASS_TINTS[]  = { 0, 40, 90, 0, 0, 0, 0, 30, 0 };
static const int   GLASS_BLUR[]   = { 0, 1, 1, 1, 1, 1, 1, 1, 1 };
static const char *GLASS_NAMES[]  = { "Líquido", "Medio", "Esmerilado", "Sólido", "Carbono",
                                      "Metal cepillado", "Neón", "Holográfico", "Retro CRT" };
#define GLASS_N 9
static const char *CASE_NAMES[]   = { "Automático", "Azul", "Negro" };
static const char *LAYOUT_NAMES[] = { "Órbita", "Editorial", "Constelación", "Sistema solar", "Clásico",
                                      "Rueda", "Revelado", "Clásico vertical" };
#define LAYOUT_N      8
#define LAYOUT_WHEEL  5
#define LAYOUT_VCLASSIC 7
#define VERTICAL_NAV(l) ((l) == LAYOUT_WHEEL || (l) == LAYOUT_VCLASSIC)
#define LAYOUT_CLASSIC 4
static const char *FOLDER_PRESETS[] = { "Acción", "Aventura", "Carreras", "Deportes", "Shooters", "Lucha",
                                        "Rol", "Terror", "Plataformas", "Familiar", "Retro", "Multijugador",
                                        "Pendientes", "Terminados", "Multimedia", "Utilidades" };
#define FOLDER_PRESETS_N (int)(sizeof(FOLDER_PRESETS) / sizeof(FOLDER_PRESETS[0]))
#define FOLDERS_PATH LM_DIR "/folders.txt"
static game_t folder_items[32];

static struct { int accent, art, sort, glass, cases, layout, bgmode, bgwhich, sfx, sfxvol, music, musicvol,
                font, fontsize, textcolor, hidetabs, hidepad, hidebtns, gamesnd; } settings = { .sfxvol = 6, .musicvol = 4, .fontsize = 1, .gamesnd = 1 };

enum { OPT_LAYOUT, OPT_FOLDER, OPT_ACCENT, OPT_FONT, OPT_FONTSIZE, OPT_TEXTCOLOR, OPT_BGMODE, OPT_BGWHICH, OPT_ART, OPT_GLASS, OPT_CASE, OPT_TABS, OPT_PAD, OPT_BTNS, OPT_SORT,
       OPT_SFX, OPT_SFXVOL, OPT_MUSIC, OPT_MUSICVOL, OPT_GAMESND, OPT_AUTOSTART, OPT_DIRECT, OPT_RESCAN, OPT_THEME, OPT_HOME, OPT_N };

#define AUTOSTART_PATH LM_DIR "/autostart"
#define DIRECT_PATH    LM_DIR "/direct"    /* homebrew.js abre LauncherMount al cargar la lista */

static int flag_on(const char *path) {
  FILE *f = fopen(path, "r");
  if (!f) return 0;
  fclose(f);
  return 1;
}

static void flag_set(const char *path, int on) {
  if (on) { FILE *f = fopen(path, "w"); if (f) fclose(f); }
  else remove(path);
}

static int autostart_on(void) {
  FILE *f = fopen(AUTOSTART_PATH, "r");
  if (!f) return 0;
  fclose(f);
  return 1;
}

static void autostart_set(int on) {
  if (on) { FILE *f = fopen(AUTOSTART_PATH, "w"); if (f) fclose(f); }
  else remove(AUTOSTART_PATH);
}

static void load_settings(void) {
  char line[64];
  FILE *f = fopen(SETTINGS_PATH, "r");
  if (!f) return;
  while (fgets(line, sizeof(line), f)) {
    sscanf(line, "accent=%d", &settings.accent);
    sscanf(line, "art=%d", &settings.art);
    sscanf(line, "sort=%d", &settings.sort);
    sscanf(line, "glass=%d", &settings.glass);
    sscanf(line, "case=%d", &settings.cases);
    sscanf(line, "layout=%d", &settings.layout);
    sscanf(line, "bgmode=%d", &settings.bgmode);
    sscanf(line, "bgwhich=%d", &settings.bgwhich);
    sscanf(line, "sfx=%d", &settings.sfx);
    sscanf(line, "sfxvol=%d", &settings.sfxvol);
    sscanf(line, "music=%d", &settings.music);
    sscanf(line, "musicvol=%d", &settings.musicvol);
    sscanf(line, "font=%d", &settings.font);
    sscanf(line, "fontsize=%d", &settings.fontsize);
    sscanf(line, "textcolor=%d", &settings.textcolor);
    sscanf(line, "hidetabs=%d", &settings.hidetabs);
    sscanf(line, "hidepad=%d", &settings.hidepad);
    sscanf(line, "hidebtns=%d", &settings.hidebtns);
    sscanf(line, "gamesnd=%d", &settings.gamesnd);
  }
  fclose(f);
  if (settings.accent < 0 || settings.accent >= ACCENTS_N) settings.accent = 0;
  if (settings.art < 0 || settings.art > 2) settings.art = 0;
  if (settings.sort < 0 || settings.sort > 1) settings.sort = 0;
  if (settings.glass < 0 || settings.glass >= GLASS_N) settings.glass = 0;
  if (settings.cases < 0 || settings.cases > 2) settings.cases = 0;
  if (settings.layout < 0 || settings.layout >= LAYOUT_N) settings.layout = 0;
  if (settings.bgmode < 0 || settings.bgmode >= BG_MODES) settings.bgmode = 0;
  if (settings.bgwhich < 0) settings.bgwhich = 0;
  if (settings.sfx < 0 || settings.sfx > 3) settings.sfx = 0;
  if (settings.sfxvol < 0 || settings.sfxvol > 10) settings.sfxvol = 6;
  if (settings.music < 0 || settings.music > 1) settings.music = 0;
  if (settings.musicvol < 0 || settings.musicvol > 10) settings.musicvol = 4;
  if (settings.font < 0) settings.font = 0;
  if (settings.fontsize < 0 || settings.fontsize > 2) settings.fontsize = 1;
  if (settings.textcolor < 0 || settings.textcolor >= TEXT_COLORS_N) settings.textcolor = 0;
}

static void save_settings(void) {
  FILE *f = fopen(SETTINGS_PATH, "w");
  if (!f) return;
  fprintf(f, "accent=%d\nart=%d\nsort=%d\nglass=%d\ncase=%d\nlayout=%d\n", settings.accent,
          settings.art, settings.sort, settings.glass, settings.cases, settings.layout);
  fprintf(f, "bgmode=%d\nbgwhich=%d\nsfx=%d\nsfxvol=%d\nmusic=%d\nmusicvol=%d\n", settings.bgmode,
          settings.bgwhich, settings.sfx, settings.sfxvol, settings.music, settings.musicvol);
  fprintf(f, "font=%d\nfontsize=%d\ntextcolor=%d\n", settings.font, settings.fontsize, settings.textcolor);
  fprintf(f, "hidetabs=%d\nhidepad=%d\nhidebtns=%d\ngamesnd=%d\n", settings.hidetabs, settings.hidepad, settings.hidebtns, settings.gamesnd);
  fclose(f);
}

static void apply_settings(theme_t *t) {
  t->accent = ACCENTS[settings.accent];
  t->art_alpha = ART_LEVELS[settings.art];
  t->glass_tint = GLASS_TINTS[settings.glass];
  t->glass_style = settings.glass;
  t->glass_blur = GLASS_BLUR[settings.glass];
  t->case_mode = settings.cases;
  t->layout = settings.layout;
  t->bg_mode = settings.bgmode;
  /* tipo de letra */
  if (settings.font >= font_count()) settings.font = 0;
  if (settings.font < FONT_PRESETS_N) {
    if (settings.font > 0) {              /* el 0 respeta lo que diga theme.ini */
      snprintf(t->font, sizeof(t->font), "%s", FONT_PRESETS[settings.font].body);
      snprintf(t->font_bold, sizeof(t->font_bold), "%s", FONT_PRESETS[settings.font].bold);
    }
    t->font_synth_bold = FONT_PRESETS[settings.font].synth;
  } else {
    const char *u = user_fonts[settings.font - FONT_PRESETS_N];
    snprintf(t->font, sizeof(t->font), USER_FONTS "/%s", u);
    snprintf(t->font_bold, sizeof(t->font_bold), USER_FONTS "/%s", u);
    t->font_synth_bold = 1;
  }
  t->font_scale = FONT_SCALES[settings.fontsize];
  /* color del texto; el secundario es el mismo, más apagado */
  SDL_Color c = settings.textcolor == TEXT_SAME_AS_ACCENT ? t->accent : TEXT_COLORS[settings.textcolor];
  if (settings.textcolor) {
    t->text = c;
    t->text_dim = (SDL_Color){ (Uint8)(c.r * 0.62f), (Uint8)(c.g * 0.62f), (Uint8)(c.b * 0.62f), 255 };
  }
}

/* Fondo y sonido según los ajustes (necesitan el renderizador). */
static void apply_media(SDL_Renderer *r) {
  int n = bg_count(settings.bgmode);
  if (settings.bgmode != BG_ART && n && settings.bgwhich >= n) settings.bgwhich = 0;
  bg_select(r, settings.bgmode, settings.bgwhich);
  sound_config(settings.sfx, settings.sfxvol, settings.music, settings.musicvol);
}

static void vol_bar(char *out, int v) {
  /* 0.89: las fuentes no traen ▮▯ (salían cajas iguales) */
  /* 0.90: marca para que ui.c dibuje la barra gráfica (0..10) */
  out[0] = '\x01'; out[1] = (char)('0' + (v < 0 ? 0 : v > 10 ? 10 : v)); out[2] = 0;
}

static void trace(const char *step);
static void load_theme(theme_t *t, fonts_t *f) {
  theme_defaults(t);
  trace("tema: valores de serie");
  if (theme_load(t, THEME_PATH)) theme_load(t, LM_APP_BASE "/theme.ini"); /* copia de la carpeta del homebrew */
  trace("tema: theme.ini leido");
  apply_settings(t);
  trace("tema: ajustes aplicados");
  {                                     /* 0.57: fuentes de serie con ruta absoluta */
    char *ps[] = { t->font, t->font_bold, t->font_serif };
    size_t sz[] = { sizeof(t->font), sizeof(t->font_bold), sizeof(t->font_serif) };
    char buf[512];
    for (int i = 0; i < 3; i++)
      if (ps[i][0] && ps[i][0] != '/') {
        snprintf(buf, sizeof(buf), LM_APP_BASE "/%s", ps[i]);
        snprintf(ps[i], sz[i], "%s", buf);
      }
  }
  ui_fonts_close(f);
  trace("tema: abriendo fuentes...");
  trace(t->font);
  if (ui_fonts_open(f, t)) fprintf(stderr, "launchermount: no se pudo abrir la fuente %s\n", t->font);
  {                                     /* 0.56: diagnóstico de los textos */
    char msg[900], cwd[256] = "?";
    trace("tema: fuentes abiertas");
#ifndef LM_NATIVE
    if (!getcwd(cwd, sizeof(cwd))) snprintf(cwd, sizeof(cwd), "?");
#endif
    snprintf(msg, sizeof(msg), "fuentes: cwd=%s font=%s (%s) bold=%s (%s) ajuste=%d tam=%d color=%d body=%p",
             cwd, t->font, access(t->font, R_OK) ? "NO" : "ok", t->font_bold, access(t->font_bold, R_OK) ? "NO" : "ok",
             settings.font, settings.fontsize, settings.textcolor, (void *)f->body);
    trace(msg);
    if (!f->body) trace(TTF_GetError());
  }
}

/* Icono generado: círculo de color con texto, para las entradas de Sistema. */
static int add_system_entry(SDL_Renderer *r, const theme_t *t, game_t *g, const char *id,
                            const char *name, const char *l1, const char *l2, SDL_Color bg) {
  SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, 512, 512, 32, SDL_PIXELFORMAT_ARGB8888);
  TTF_Font *big = TTF_OpenFont(t->font_bold, 90);
  if (!s) return 0;
  SDL_FillRect(s, NULL, SDL_MapRGBA(s->format, bg.r, bg.g, bg.b, 255));
  if (big) {
    const char *lines[] = { l1, l2 };
    for (int i = 0; i < 2; i++) {
      SDL_Surface *txt = lines[i] ? TTF_RenderUTF8_Blended(big, lines[i], t->bg) : NULL;
      if (txt) {
        SDL_Rect dst = { (512 - txt->w) / 2, 150 + i * 110, txt->w, txt->h };
        SDL_BlitSurface(txt, NULL, s, &dst);
        SDL_FreeSurface(txt);
      }
    }
    TTF_CloseFont(big);
  }
  memset(g, 0, sizeof(*g));
  snprintf(g->title_id, sizeof(g->title_id), "%s", id);
  snprintf(g->name, sizeof(g->name), "%s", name);
  g->category = CAT_SYSTEM;
  SDL_Surface *rs = gfx_round(s, 160);
  g->round = rs ? SDL_CreateTextureFromSurface(r, rs) : NULL;
  if (rs) SDL_FreeSurface(rs);
  g->icon = SDL_CreateTextureFromSurface(r, s);
  SDL_FreeSurface(s);
  return 1;
}

static void load_folders(void);

static void scan(SDL_Renderer *r, const theme_t *t) {
  SDL_Color blue = { 0x8F, 0xD3, 0xFF, 0xFF };
  library_free(games, game_count);
  game_count = library_scan(r, games, LIB_MAX - 2);
  game_count += add_system_entry(r, t, &games[game_count], HOME_ID, "Inicio de PS5",
                                 "INICIO", "PS5", t->accent);
  game_count += add_system_entry(r, t, &games[game_count], RESCAN_ID, "Volver a escanear",
                                 "ESCA", "NEAR", blue);
  library_load_favorites(games, game_count);
  load_folders();
}

static int by_fav_then_name(const void *a, const void *b) {
  const game_t *x = *(game_t * const *)a, *y = *(game_t * const *)b;
  if (settings.sort == 1 && x->fav != y->fav) return y->fav - x->fav;
  return strcasecmp(x->name, y->name);
}

/* ---------- carpetas (diseño Clásico) ----------
 * /data/launchermount/folders.txt: una línea "TITLEID|Carpeta" por juego. */
static void load_folders(void) {
  char line[96];
  FILE *f = fopen(FOLDERS_PATH, "r");
  if (!f) return;
  while (fgets(line, sizeof(line), f)) {
    char *bar = strchr(line, '|');
    if (!bar) continue;
    *bar = 0;
    char *name = bar + 1;
    name[strcspn(name, "\r\n")] = 0;
    for (int i = 0; i < game_count; i++)
      if (!strcmp(games[i].title_id, line)) snprintf(games[i].folder, sizeof(games[i].folder), "%s", name);
  }
  fclose(f);
}

static void save_folders(void) {
  FILE *f = fopen(FOLDERS_PATH, "w");
  if (!f) return;
  for (int i = 0; i < game_count; i++)
    if (games[i].folder[0]) fprintf(f, "%s|%s\n", games[i].title_id, games[i].folder);
  fclose(f);
}

/* Nombres de carpeta en uso (todas las pestañas), sin repetir. */
static int folder_names(const char *out[], int max) {
  int n = 0;
  for (int i = 0; i < game_count && n < max; i++) {
    if (!games[i].folder[0]) continue;
    int dup = 0;
    for (int k = 0; k < n; k++) if (!strcmp(out[k], games[i].folder)) dup = 1;
    if (!dup) out[n++] = games[i].folder;
  }
  return n;
}

/* Rellena la lista de la pestaña y cuenta cada pestaña. En el diseño Clásico
 * agrupa en carpetas: primero las carpetas y después los juegos sueltos; con una
 * carpeta abierta, solo su contenido. */
static void build_view(view_t *v) {
  static game_t *tmp[LIB_MAX];
  int n = 0, classic = (settings.layout == LAYOUT_CLASSIC || settings.layout == LAYOUT_VCLASSIC) && v->tab != CAT_SYSTEM;
  memset(v->tab_counts, 0, sizeof(v->tab_counts));
  v->items = items;
  v->count = 0;
  for (int i = 0; i < game_count; i++) {
    v->tab_counts[games[i].category]++;
    if (games[i].category == v->tab) tmp[n++] = &games[i];
  }
  if (v->tab != CAT_SYSTEM) qsort(tmp, n, sizeof(game_t *), by_fav_then_name);

  if (!classic) {
    v->folder[0] = 0;
    memcpy(items, tmp, n * sizeof(game_t *));
    v->count = n;
  } else if (v->folder[0]) {
    for (int i = 0; i < n; i++) if (!strcmp(tmp[i]->folder, v->folder)) items[v->count++] = tmp[i];
    if (!v->count) { v->folder[0] = 0; build_view(v); return; }   /* se ha quedado vacía */
  } else {
    int nf = 0;
    for (int i = 0; i < n; i++) {                         /* carpetas, en orden alfabético */
      if (!tmp[i]->folder[0]) continue;
      int k;
      for (k = 0; k < nf; k++) if (!strcmp(folder_items[k].name, tmp[i]->folder)) break;
      if (k == nf) {
        if (nf == (int)(sizeof(folder_items) / sizeof(folder_items[0]))) continue;
        memset(&folder_items[nf], 0, sizeof(game_t));
        snprintf(folder_items[nf].name, sizeof(folder_items[nf].name), "%s", tmp[i]->folder);
        snprintf(folder_items[nf].title_id, sizeof(folder_items[nf].title_id), "CARPETA");
        folder_items[nf].category = v->tab;
        folder_items[nf].is_folder = 1;
        folder_items[nf].art_lum = -1;
        nf++;
      }
      game_t *fd = &folder_items[k];
      if (fd->members < 4) fd->mini[fd->members] = tmp[i]->tile ? tmp[i]->tile : tmp[i]->icon;
      fd->members++;
    }
    for (int a = 0; a < nf; a++)
      for (int b = a + 1; b < nf; b++)
        if (strcasecmp(folder_items[a].name, folder_items[b].name) > 0) {
          game_t t = folder_items[a]; folder_items[a] = folder_items[b]; folder_items[b] = t;
        }
    for (int k = 0; k < nf; k++) items[v->count++] = &folder_items[k];
    for (int i = 0; i < n; i++) if (!tmp[i]->folder[0]) items[v->count++] = tmp[i];
  }
  if (v->sel >= v->count) v->sel = v->count ? v->count - 1 : 0;
}

/* Submenú "Mover a carpeta": Sin carpeta, las carpetas que hay y una nueva. */
static game_t *move_target;
static int     move_new;           /* índice en FOLDER_PRESETS para "Nueva carpeta" */
static const char *move_names[12];
static int     move_n;

static void fill_move(view_t *v) {
  move_n = folder_names(move_names, 12);
  v->opts_n = 0;
  v->opts[v->opts_n].label = "Sin carpeta";
  snprintf(v->opts[v->opts_n++].value, 48, "%s", move_target && !move_target->folder[0] ? "✓" : "");
  for (int i = 0; i < move_n && v->opts_n < OPT_MAX - 1; i++) {
    v->opts[v->opts_n].label = move_names[i];
    snprintf(v->opts[v->opts_n++].value, 48, "%s",
             move_target && !strcmp(move_target->folder, move_names[i]) ? "✓" : "");
  }
  v->opts[v->opts_n].label = "Nueva carpeta";
  snprintf(v->opts[v->opts_n++].value, 48, "‹ %s ›", FOLDER_PRESETS[move_new]);
  if (v->opts_cur >= v->opts_n) v->opts_cur = v->opts_n - 1;
}

static void fill_options(view_t *v) {
  static const char *labels[OPT_N] = { "Diseño", "Mover a carpeta", "Color de acento",
                                       "Tipo de letra", "Tamaño del texto", "Color del texto", "Fondo", "Cuál",
                                       "Arte del juego", "Cristal", "Estuche", "Pestañas", "Guía del mando", "Botones", "Ordenar por",
                                       "Sonidos", "Volumen efectos", "Música", "Volumen música", "Música del juego",
                                       "Abrir al arrancar", "Apertura directa",
                                       "Volver a escanear", "Recargar tema", "Inicio de PS5" };
  v->opts_n = OPT_N;
  v->opts_title = NULL;
  for (int i = 0; i < OPT_N; i++) { v->opts[i].label = labels[i]; v->opts[i].value[0] = 0; }
  snprintf(v->opts[OPT_LAYOUT].value, 48, "‹ %s ›", LAYOUT_NAMES[settings.layout]);
  {
    const game_t *g = v->count ? v->items[v->sel] : NULL;
    snprintf(v->opts[OPT_FOLDER].value, 48, "%s",
             !g || g->is_folder || g->category == CAT_SYSTEM ? "—" : g->folder[0] ? g->folder : "Sin carpeta");
  }
  snprintf(v->opts[OPT_ACCENT].value, 48, "‹ %s ›", ACCENT_NAMES[settings.accent]);
  snprintf(v->opts[OPT_ART].value, 48, "‹ %s ›", ART_NAMES[settings.art]);
  snprintf(v->opts[OPT_BGMODE].value, 48, "‹ %s ›", BG_MODE_NAMES[settings.bgmode]);
  snprintf(v->opts[OPT_FONT].value, 48, "‹ %.26s ›", settings.font < FONT_PRESETS_N ? FONT_PRESETS[settings.font].name
                                                 : user_fonts[settings.font - FONT_PRESETS_N]);
  snprintf(v->opts[OPT_FONTSIZE].value, 48, "‹ %s ›", FONT_SIZE_NAMES[settings.fontsize]);
  snprintf(v->opts[OPT_TEXTCOLOR].value, 48, "‹ %s ›", TEXT_COLOR_NAMES[settings.textcolor]);
  if (settings.bgmode == BG_ART) snprintf(v->opts[OPT_BGWHICH].value, 48, "—");
  else if (!bg_count(settings.bgmode)) snprintf(v->opts[OPT_BGWHICH].value, 48, "Carpeta vacía");
  else snprintf(v->opts[OPT_BGWHICH].value, 48, "‹ %.30s ›", bg_name(settings.bgmode, settings.bgwhich));
  snprintf(v->opts[OPT_SFX].value, 48, "‹ %s ›", SFX_NAMES[settings.sfx]);
  vol_bar(v->opts[OPT_SFXVOL].value, settings.sfxvol);
  if (!sound_song_count()) snprintf(v->opts[OPT_MUSIC].value, 48, "Sin canciones");
  else snprintf(v->opts[OPT_MUSIC].value, 48, "‹ %s ›", settings.music ? "Sí" : "No");
  vol_bar(v->opts[OPT_MUSICVOL].value, settings.musicvol);
  snprintf(v->opts[OPT_GAMESND].value, 48, "‹ %s ›", settings.gamesnd ? "Sí" : "No");
  snprintf(v->opts[OPT_SORT].value, 48, "‹ %s ›", SORT_NAMES[settings.sort]);
  snprintf(v->opts[OPT_GLASS].value, 48, "‹ %s ›", GLASS_NAMES[settings.glass]);
  snprintf(v->opts[OPT_CASE].value, 48, "‹ %s ›", CASE_NAMES[settings.cases]);
  snprintf(v->opts[OPT_TABS].value, 48, "‹ %s ›", settings.hidetabs ? "Ocultas" : "Visibles");
  snprintf(v->opts[OPT_PAD].value, 48, "‹ %s ›", settings.hidepad ? "Oculta" : "Visible");
  snprintf(v->opts[OPT_BTNS].value, 48, "‹ %s ›", settings.hidebtns ? "Ocultos" : "Visibles");
  snprintf(v->opts[OPT_AUTOSTART].value, 48, "‹ %s ›", autostart_on() ? "Sí" : "No");
  snprintf(v->opts[OPT_DIRECT].value, 48, "‹ %s ›", flag_on(DIRECT_PATH) ? "Sí" : "No");
  snprintf(v->opts[OPT_RESCAN].value, 48, "%d títulos", game_count - 2);
}

static void read_system_info(view_t *v) {
  struct ifaddrs *ifa, *i;
  struct statvfs st;
  v->ip[0] = 0;
  if (getifaddrs(&ifa) == 0) {
    for (i = ifa; i; i = i->ifa_next) {
      if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !strncmp(i->ifa_name, "lo", 2)) continue;
      inet_ntop(AF_INET, &((struct sockaddr_in *)i->ifa_addr)->sin_addr, v->ip, sizeof(v->ip));
      if (strncmp(v->ip, "0.", 2)) break;
      v->ip[0] = 0;
    }
    freeifaddrs(ifa);
  }
  v->free_space[0] = 0;
  if (statvfs("/user", &st) == 0)
    snprintf(v->free_space, sizeof(v->free_space), "Libre %.0f GB",
             (double)st.f_bavail * st.f_frsize / 1e9);
}

/* Última imagen de la interfaz, guardada al lanzar un juego: al volver se
 * muestra nada más abrir la ventana, mientras se carga todo lo demás. */
#define LAST_FRAME LM_DIR "/cache/last.bmp"

/* Efecto de televisor antigua sobre la imagen `frame`: apagado (off = 1, la
 * imagen se aplasta en una línea, la línea en un punto y se apaga) o encendido
 * (off = 0, al revés). Unos 0,4 s. */
static void tv_effect(SDL_Renderer *screen, SDL_Texture *frame, int off) {
  const int steps = 24;
  int w, h;
  SDL_GetRendererOutputSize(screen, &w, &h);
  SDL_SetRenderDrawBlendMode(screen, SDL_BLENDMODE_ADD);
  for (int i = 0; i <= steps; i++) {
    float t = (float)(off ? i : steps - i) / steps;   /* 0 = imagen entera, 1 = negro */
    SDL_SetRenderDrawColor(screen, 0, 0, 0, 255);
    SDL_RenderClear(screen);
    if (t < 0.55f) {                                   /* se aplasta en vertical y se aclara */
      float k = t / 0.55f, f = (1 - k) * (1 - k);
      int lh = (int)(h * f); if (lh < 4) lh = 4;
      SDL_Rect d = { 0, (h - lh) / 2, w, lh };
      SDL_RenderCopy(screen, frame, NULL, &d);
      SDL_SetRenderDrawColor(screen, 255, 255, 255, (Uint8)(200 * k));
      SDL_RenderFillRect(screen, &d);
    } else if (t < 0.85f) {                            /* la línea se encoge a un punto */
      float k = (t - 0.55f) / 0.3f;
      int lw = (int)(w * (1 - k) * (1 - k)); if (lw < 8) lw = 8;
      SDL_Rect d = { (w - lw) / 2, h / 2 - 2, lw, 4 };
      SDL_SetRenderDrawColor(screen, 235, 245, 255, 255);
      SDL_RenderFillRect(screen, &d);
    } else {                                           /* el punto se apaga */
      Uint8 c = (Uint8)(255 * (1 - (t - 0.85f) / 0.15f));
      SDL_Rect d = { w / 2 - 5, h / 2 - 5, 10, 10 };
      SDL_SetRenderDrawColor(screen, c, c, c, 255);
      SDL_RenderFillRect(screen, &d);
    }
    SDL_RenderPresent(screen);
    SDL_Delay(16);
  }
  SDL_SetRenderDrawBlendMode(screen, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawColor(screen, 0, 0, 0, 255);
}

/* Traza de arranque (diagnóstico de la app LMNT00001): /data/launchermount/launchermount.log */
void lm_trace(const char *s);
static void trace(const char *step);
void lm_trace(const char *s) { trace(s); }
#ifdef LM_NATIVE
void hui_heap_stats(size_t *live, size_t *peak, size_t *blocks, size_t *failures);
size_t hui_heap_capacity(void);
static void trace_heap(const char *when) {
  size_t live, peak, blocks, fails; char m[160];
  hui_heap_stats(&live, &peak, &blocks, &fails);
  snprintf(m, sizeof m, "memoria (%s): en uso %zu MB, pico %zu MB de %zu MB, fallos %zu",
           when, live >> 20, peak >> 20, hui_heap_capacity() >> 20, fails);
  trace(m);
}
#else
#define trace_heap(w) do { } while (0)
#endif
static void trace(const char *step) {
  /* 0.63: solo con /data/launchermount/debug (vacío) existe el registro paso a paso */
  static int on = -1;
  if (on < 0) on = !access("/data/launchermount/debug", F_OK);
  if (!on) return;
  FILE *f = fopen("/data/launchermount/launchermount.log", "a");
  if (f) { fprintf(f, "%ld %s\n", (long)time(NULL), step); fclose(f); }
}


#ifdef LM_NATIVE
/* ---- 0.60: LauncherMount como app nativa (LMNT00001) ----
 * El agente (payload) hace lo que una app no puede: lanzar juegos y leer /user.
 * Si no está en marcha, la app lo carga ella misma con el cargador de ELF (9021). */
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
void hui_release_splash(void);

static int port_up(int port) {
  struct sockaddr_in sa;
  int s = socket(AF_INET, SOCK_STREAM, 0), r;
  if (s < 0) return 0;
  memset(&sa, 0, sizeof(sa));
  sa.sin_len = sizeof(sa); sa.sin_family = AF_INET; sa.sin_port = htons(port); sa.sin_addr.s_addr = htonl(0x7f000001);
  r = connect(s, (struct sockaddr *)&sa, sizeof(sa));
  close(s);
  return r == 0;
}

static void native_agent(void) {
  char buf[65536];
  struct sockaddr_in sa;
  int fd, s, n;
  /* 0.63: un agente anterior (sin el índice list.txt del espejo) se sustituye */
  if (port_up(9095)) {
    FILE *pf = fopen(LM_DIR "/agent.proto", "r");
    int proto = 0;
    if (pf) { if (fscanf(pf, "%d", &proto) != 1) proto = 0; fclose(pf); }
    if (proto >= 11) return;           /* 0.87: el 11 copia música y fondos .dds */
  }
  trace(port_up(9095) ? "agente: version antigua, se carga el nuevo" : "agente: no responde, se carga");
  if ((fd = open(LM_APP_BASE "/assets/lm-agent.elf", O_RDONLY)) < 0) { trace("agente: falta lm-agent.elf"); return; }
  if ((s = socket(AF_INET, SOCK_STREAM, 0)) < 0) { close(fd); return; }
  memset(&sa, 0, sizeof(sa));
  sa.sin_len = sizeof(sa); sa.sin_family = AF_INET; sa.sin_port = htons(9021); sa.sin_addr.s_addr = htonl(0x7f000001);
  if (connect(s, (struct sockaddr *)&sa, sizeof(sa))) { trace("agente: no hay cargador en 9021"); close(s); close(fd); return; }
  while ((n = read(fd, buf, sizeof(buf))) > 0) if (write(s, buf, n) != n) break;
  close(fd); close(s);
  for (int i = 0; i < 50 && !port_up(9095); i++) usleep(100 * 1000);
  trace(port_up(9095) ? "agente: cargado" : "agente: sigue sin responder");
}

/* pide al agente la biblioteca y espera (máx. 8 s) a que tenga iconos y nombres */
static void native_mirror(void) {
  long t0 = (long)time(NULL), t = 0;
  int phase = 0;
  FILE *f = fopen(LM_DIR "/mirror.req", "w");
  if (f) fclose(f);
  for (int i = 0; i < 80; i++) {
    FILE *s = fopen(LM_DIR "/mirror/.stamp", "r");
    if (s) { if (fscanf(s, "%ld %d", &t, &phase) != 2) t = 0; fclose(s); }
    if (t >= t0 && phase >= 1) { trace("biblioteca lista"); return; }
    usleep(100 * 1000);
  }
  trace("biblioteca: el agente no contestó a tiempo (se usa la anterior)");
}
#endif

static int real_main(int argc, char **argv);

/* En la app LMNT00001 el hilo principal es el del eboot anfitrión, y SDL se
 * caía al usar su almacenamiento por hilo (TLS). Se ejecuta todo en un hilo
 * nuevo de pthread, con su TLS completo (con websrv no cambia nada). */
struct main_args { int argc; char **argv; int rc; };
static void *main_thread(void *p) {
  struct main_args *a = p;
  a->rc = real_main(a->argc, a->argv);
  return NULL;
}

int main(int argc, char **argv) {
  struct main_args a = { argc, argv, 0 };
  pthread_attr_t at;
  pthread_t th;
  trace("main");
  pthread_attr_init(&at);
  pthread_attr_setstacksize(&at, 16 * 1024 * 1024);
  if (pthread_create(&th, &at, main_thread, &a)) { trace("pthread_create fallo"); return real_main(argc, argv); }
  pthread_join(th, NULL);
  return a.rc;
}

static int real_main(int argc, char **argv) {
  int trig_l = 0, trig_r = 0;
  trace("hilo nuevo");
  /* 0.55: las fuentes de serie van con ruta relativa (assets/...): se fija la
   * carpeta de la app, la abra quien la abra (agente, websrv, autoarranque). */
  if (chdir(LM_APP_BASE)) trace("chdir fallo");
#ifdef LM_NATIVE
  hui_release_splash();               /* SDL oculta el splash al abrir el vídeo */
  native_agent();
  native_mirror();
#endif
  if (!flag_on(LM_DIR "/direct_init")) {           /* 0.18: apertura directa activada de serie */
    flag_set(DIRECT_PATH, 1);
    flag_set(LM_DIR "/direct_init", 1);
  }
  SDL_Window *win;
  SDL_Renderer *screen, *ren;
  SDL_Surface *canvas;
  SDL_Texture *frame;
  theme_t theme;
  fonts_t fonts = { 0 };
  view_t view;
  anim_t anim;
  int running = 1;
  Uint32 last, status_until = 0, info_at = 0;

  /* por partes, con traza: en la app LMNT00001 se caía dentro de SDL_Init */
  {
    static const struct { Uint32 f; const char *n; } sub[] = {
      { SDL_INIT_EVENTS, "events" }, { SDL_INIT_VIDEO, "video" },
      { SDL_INIT_GAMECONTROLLER, "gamecontroller" }, { SDL_INIT_AUDIO, "audio" } };
    char t[64];
    /* qué parte de SDL_InitSubSystem(EVENTS) cae en la app LMNT00001 */
    for (unsigned i = 0; i < sizeof(sub) / sizeof(sub[0]); i++) {
      snprintf(t, sizeof(t), "SDL %s...", sub[i].n); trace(t);
      if (SDL_InitSubSystem(sub[i].f)) { snprintf(t, sizeof(t), "SDL %s fallo: %.30s", sub[i].n, SDL_GetError()); trace(t); }
    }
  }
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS | SDL_INIT_AUDIO)) {
    fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
    trace("SDL_Init fallo");
    return 1;
  }
  trace("SDL_Init ok");
  IMG_Init(IMG_INIT_PNG | IMG_INIT_JPG);
  TTF_Init();

  win = SDL_CreateWindow("LauncherMount", 0, 0, 1920, 1080, SDL_WINDOW_FULLSCREEN);
  SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
#ifdef LM_NATIVE
  /* en la app no hay OpenGL (osmesa se carga con dlopen): solo el renderer por software */
  screen = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
#else
  screen = SDL_CreateRenderer(win, -1, SDL_RENDERER_PRESENTVSYNC);
  if (!screen) screen = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
#endif
  trace(!win ? "ventana fallo" : !screen ? "renderer fallo" : "ventana+renderer ok");
  canvas = SDL_CreateRGBSurfaceWithFormat(0, UI_W, UI_H, 32, SDL_PIXELFORMAT_ARGB8888);
  ren = canvas ? SDL_CreateSoftwareRenderer(canvas) : NULL;
  frame = screen ? SDL_CreateTexture(screen, SDL_PIXELFORMAT_ARGB8888,
                                     SDL_TEXTUREACCESS_STREAMING, UI_W, UI_H) : NULL;
  if (!win || !screen || !ren || !frame) {
    fprintf(stderr, "ventana/renderer: %s\n", SDL_GetError());
    return 1;
  }
  trace("lienzo ok");
  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
  /* la imagen final se copia tal cual: sin mezclar su canal alfa con lo que
   * haya en pantalla (en la PS5 se mezclaba con blanco y todo se aclaraba) */
  SDL_SetTextureBlendMode(frame, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawColor(screen, 0, 0, 0, 255);

  int shown = 0;
  {
    SDL_Surface *last_shot = SDL_LoadBMP(LAST_FRAME);
    if (last_shot && last_shot->w == UI_W && last_shot->h == UI_H &&
        SDL_BlitSurface(last_shot, NULL, canvas, NULL) == 0) {
      SDL_UpdateTexture(frame, NULL, canvas->pixels, canvas->pitch);
      tv_effect(screen, frame, 0);                     /* encendido de televisor */
      SDL_RenderClear(screen);
      SDL_RenderCopy(screen, frame, NULL, NULL);
      SDL_RenderPresent(screen);
      shown = 1;
    }
    if (last_shot) SDL_FreeSurface(last_shot);
    /* 0.80: se usa una sola vez (al volver de un juego). En la app remove() no
     * borra en /data, así que además se deja el fichero vacío: ya no se carga. */
    if (shown) {
      int rm = remove(LAST_FRAME);
      FILE *z = fopen(LAST_FRAME, "wb");
      if (z) fclose(z);
      trace(rm == 0 ? "ultima imagen: borrada" : z ? "ultima imagen: vaciada" : "ultima imagen: NO se pudo borrar ni vaciar");
    }
  }

  trace(shown ? "ultima imagen mostrada" : "sin ultima imagen");
  for (int i = 0; i < SDL_NumJoysticks(); i++)
    if (SDL_IsGameController(i)) SDL_GameControllerOpen(i);
  trace("mandos ok");

  load_settings();
  trace("ajustes ok");
  scan_user_fonts();
  trace("fuentes del usuario ok");
  load_theme(&theme, &fonts);
  trace("tema ok");
  bg_scan();
  trace("fondos ok");
  if (sound_init()) fprintf(stderr, "launchermount: sin audio: %s\n", SDL_GetError());
  trace("sonido ok");
  apply_media(ren);
  trace("media ok");

  if (!shown) {                                  /* sin imagen guardada: pantalla de carga */
    ui_draw_loading(ren, &theme, &fonts, "Cargando biblioteca...");
    SDL_UpdateTexture(frame, NULL, canvas->pixels, canvas->pitch);
    SDL_RenderCopy(screen, frame, NULL, NULL);
    SDL_RenderPresent(screen);
  }

  memset(&view, 0, sizeof(view));
  memset(&anim, 0, sizeof(anim));
  trace("biblioteca...");
  scan(ren, &theme);
  trace("biblioteca ok");
  trace_heap("tras la biblioteca");
  view.tab = CAT_GAME;
  build_view(&view);
  { char m[64]; snprintf(m, sizeof m, "vista ok (%d en la pestana, %d juegos)", view.count, game_count); trace(m); }
  fill_options(&view);
  trace("opciones ok");
  read_system_info(&view);
  trace("info del sistema ok");
  ui_anim_init(&anim, view.sel);
  last = SDL_GetTicks();
  unsigned long frames = 0;
#ifdef LM_NATIVE
  {                                         /* 0.63: pruebas sueltas antes del primer dibujo */
    time_t now = time(NULL);
    trace("prueba: localtime...");
    struct tm *lt = localtime(&now);
    trace(lt ? "prueba: localtime ok" : "prueba: localtime NULL");
    trace("prueba: texto...");
    SDL_Surface *ts = TTF_RenderUTF8_Blended(fonts.body, "Prueba", theme.text);
    trace(ts ? "prueba: texto ok" : "prueba: texto NULL");
    if (ts) SDL_FreeSurface(ts);
  }
#endif

  while (running) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      int btn = -1;
      if (e.type == SDL_QUIT) { trace("evento SDL_QUIT"); running = 0; }
      else if (e.type == SDL_CONTROLLERDEVICEADDED) SDL_GameControllerOpen(e.cdevice.which);
      else if (e.type == SDL_CONTROLLERBUTTONDOWN) btn = e.cbutton.button;
      else if (e.type == SDL_KEYDOWN) {
        switch (e.key.keysym.sym) {
          case SDLK_LEFT:   btn = SDL_CONTROLLER_BUTTON_DPAD_LEFT; break;
          case SDLK_RIGHT:  btn = SDL_CONTROLLER_BUTTON_DPAD_RIGHT; break;
          case SDLK_UP:     btn = SDL_CONTROLLER_BUTTON_DPAD_UP; break;
          case SDLK_DOWN:   btn = SDL_CONTROLLER_BUTTON_DPAD_DOWN; break;
          case SDLK_RETURN: btn = SDL_CONTROLLER_BUTTON_A; break;
          case SDLK_ESCAPE: btn = SDL_CONTROLLER_BUTTON_B; break;
          case SDLK_x:      trig_l = trig_r = 1; break;     /* pruebas en PC: X = L2+R2 */
          case SDLK_f:      btn = SDL_CONTROLLER_BUTTON_X; break;
          case SDLK_t:      btn = SDL_CONTROLLER_BUTTON_Y; break;
          case SDLK_TAB:    btn = SDL_CONTROLLER_BUTTON_START; break;
          case SDLK_q:      btn = SDL_CONTROLLER_BUTTON_LEFTSHOULDER; break;
          case SDLK_e:      btn = SDL_CONTROLLER_BUTTON_RIGHTSHOULDER; break;
        }
      } else if (e.type == SDL_CONTROLLERAXISMOTION &&
                 (e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT ||
                  e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT)) {
        int down = e.caxis.value > 16000;                 /* L2 / R2: mantener ambos para salir */
        if (e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT) trig_l = down; else trig_r = down;
        continue;
      } else if (e.type == SDL_CONTROLLERAXISMOTION &&
                 (e.caxis.axis == SDL_CONTROLLER_AXIS_LEFTX || e.caxis.axis == SDL_CONTROLLER_AXIS_LEFTY)) {
        static int held = 0;
        int horiz = e.caxis.axis == SDL_CONTROLLER_AXIS_LEFTX;
        if (e.caxis.value < -20000 && !held) {
          btn = horiz ? SDL_CONTROLLER_BUTTON_DPAD_LEFT : SDL_CONTROLLER_BUTTON_DPAD_UP; held = 1;
        } else if (e.caxis.value > 20000 && !held) {
          btn = horiz ? SDL_CONTROLLER_BUTTON_DPAD_RIGHT : SDL_CONTROLLER_BUTTON_DPAD_DOWN; held = 1;
        } else if (e.caxis.value > -8000 && e.caxis.value < 8000) held = 0;
      }
      if (btn < 0) continue;

      /* animación del botón pulsado en el mando de la pantalla */
      switch (btn) {
        case SDL_CONTROLLER_BUTTON_A:             ui_anim_press(&anim, BTN_X); break;
        case SDL_CONTROLLER_BUTTON_B:             ui_anim_press(&anim, BTN_CIR); break;
        case SDL_CONTROLLER_BUTTON_X:             ui_anim_press(&anim, BTN_SQ); break;
        case SDL_CONTROLLER_BUTTON_Y:             ui_anim_press(&anim, BTN_TRI); break;
        case SDL_CONTROLLER_BUTTON_START:         ui_anim_press(&anim, BTN_OPT); break;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:  ui_anim_press(&anim, BTN_L1); break;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: ui_anim_press(&anim, BTN_R1); break;
        default:                                  ui_anim_press(&anim, -1); break;
      }

      switch (btn) {                                       /* sonido de cada pulsación */
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
        case SDL_CONTROLLER_BUTTON_DPAD_UP:   case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
          sound_play(SFX_MOVE); break;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
          sound_play(SFX_TAB); break;
        case SDL_CONTROLLER_BUTTON_A: case SDL_CONTROLLER_BUTTON_START:
          sound_play(SFX_OPEN); break;
        case SDL_CONTROLLER_BUTTON_B:
          sound_play(SFX_BACK); break;
      }

      if (view.opts_open && view.opts_title) {           /* ---- submenú Mover a carpeta ---- */
        int last = view.opts_n - 1;
        switch (btn) {
          case SDL_CONTROLLER_BUTTON_DPAD_UP:   if (view.opts_cur > 0) view.opts_cur--; break;
          case SDL_CONTROLLER_BUTTON_DPAD_DOWN: if (view.opts_cur < last) view.opts_cur++; break;
          case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
          case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
            if (view.opts_cur == last)
              move_new = (move_new + (btn == SDL_CONTROLLER_BUTTON_DPAD_RIGHT ? 1 : FOLDER_PRESETS_N - 1))
                         % FOLDER_PRESETS_N;
            break;
          case SDL_CONTROLLER_BUTTON_B:          /* volver a Opciones */
            view.opts_cur = OPT_FOLDER;
            fill_options(&view);
            continue;
          case SDL_CONTROLLER_BUTTON_START:
            view.opts_open = 0;
            continue;
          case SDL_CONTROLLER_BUTTON_A: {
            const char *dest = view.opts_cur == 0 ? "" : view.opts_cur == last
                               ? FOLDER_PRESETS[move_new] : move_names[view.opts_cur - 1];
            static char msg[64];
            game_t *g = move_target;
            snprintf(g->folder, sizeof(g->folder), "%s", dest);
            save_folders();
            build_view(&view);
            for (int i = 0; i < view.count; i++)
              if (view.items[i] == g || (view.items[i]->is_folder && !strcmp(view.items[i]->name, dest)))
                view.sel = i;
            ui_anim_init(&anim, view.sel);
            snprintf(msg, sizeof(msg), dest[0] ? "Movido a «%s»" : "Sacado de la carpeta", dest);
            view.status = msg; status_until = SDL_GetTicks() + 2500;
            view.opts_open = 0;
            continue;
          }
        }
        fill_move(&view);
        continue;
      }

      if (view.opts_open) {                              /* ---- menú de Opciones ---- */
        int change = 0;
        switch (btn) {
          case SDL_CONTROLLER_BUTTON_DPAD_UP:   if (view.opts_cur > 0) view.opts_cur--; break;
          case SDL_CONTROLLER_BUTTON_DPAD_DOWN: if (view.opts_cur < view.opts_n - 1) view.opts_cur++; break;
          case SDL_CONTROLLER_BUTTON_DPAD_LEFT:  change = -1; break;
          case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
          case SDL_CONTROLLER_BUTTON_A:          change = 1; break;
          case SDL_CONTROLLER_BUTTON_B:
          case SDL_CONTROLLER_BUTTON_START:      view.opts_open = 0; break;
        }
        if (change) {
          switch (view.opts_cur) {
            case OPT_LAYOUT:
              settings.layout = (settings.layout + change + LAYOUT_N) % LAYOUT_N;
              apply_settings(&theme);
              view.folder[0] = 0;
              build_view(&view);
              ui_anim_init(&anim, view.sel);
              break;
            case OPT_FOLDER:
              if (view.count && !view.items[view.sel]->is_folder &&
                  view.items[view.sel]->category != CAT_SYSTEM) {
                move_target = view.items[view.sel];
                move_new = 0;
                view.opts_title = "Mover a carpeta";
                view.opts_cur = 0;
                fill_move(&view);
                continue;
              }
              break;
            case OPT_ACCENT: settings.accent = (settings.accent + change + ACCENTS_N) % ACCENTS_N; break;
            case OPT_ART:    settings.art = (settings.art + change + 3) % 3; break;
            case OPT_BGMODE:
              settings.bgmode = (settings.bgmode + change + BG_MODES) % BG_MODES;
              settings.bgwhich = 0;
              bg_scan();
              break;
            case OPT_BGWHICH: {
              int n = bg_count(settings.bgmode);
              if (n) settings.bgwhich = (settings.bgwhich + change + n) % n;
              break;
            }
            case OPT_SFX:    settings.sfx = (settings.sfx + change + 4) % 4; break;
            case OPT_FONT:
              scan_user_fonts();
              settings.font = (settings.font + change + font_count()) % font_count();
              load_theme(&theme, &fonts);
              break;
            case OPT_FONTSIZE:
              settings.fontsize = (settings.fontsize + change + 3) % 3;
              load_theme(&theme, &fonts);
              break;
            case OPT_TEXTCOLOR:
              settings.textcolor = (settings.textcolor + change + TEXT_COLORS_N) % TEXT_COLORS_N;
              load_theme(&theme, &fonts);
              break;
            case OPT_SFXVOL: settings.sfxvol += change; if (settings.sfxvol < 0) settings.sfxvol = 0;
                             if (settings.sfxvol > 10) settings.sfxvol = 10; break;
            case OPT_MUSIC:  settings.music = !settings.music; break;
            case OPT_MUSICVOL: settings.musicvol += change; if (settings.musicvol < 0) settings.musicvol = 0;
                               if (settings.musicvol > 10) settings.musicvol = 10; break;
            case OPT_GLASS:  settings.glass = (settings.glass + change + GLASS_N) % GLASS_N; break;
            case OPT_TABS:   settings.hidetabs = !settings.hidetabs; break;
            case OPT_PAD:    settings.hidepad = !settings.hidepad; break;
            case OPT_BTNS:   settings.hidebtns = !settings.hidebtns; break;
            case OPT_GAMESND: settings.gamesnd = !settings.gamesnd; break;
            case OPT_CASE:   settings.cases = (settings.cases + change + 3) % 3; break;
            case OPT_SORT:   settings.sort = !settings.sort; build_view(&view); break;
            case OPT_AUTOSTART:
              autostart_set(!autostart_on());
              view.status = autostart_on() ? "LauncherMount se abrirá al arrancar" : "Inicio automático desactivado";
              status_until = SDL_GetTicks() + 2500;
              break;
            case OPT_DIRECT:
              flag_set(DIRECT_PATH, !flag_on(DIRECT_PATH));
              view.status = flag_on(DIRECT_PATH) ? "Homebrew Launcher abrirá LauncherMount directamente"
                                                 : "Homebrew Launcher mostrará la lista";
              status_until = SDL_GetTicks() + 3000;
              break;
            case OPT_RESCAN:
              ui_draw_loading(ren, &theme, &fonts, "Escaneando...");
              SDL_UpdateTexture(frame, NULL, canvas->pixels, canvas->pitch);
              SDL_RenderCopy(screen, frame, NULL, NULL);
              SDL_RenderPresent(screen);
              scan(ren, &theme);
              library_bg_forget();
              build_view(&view);
              ui_anim_init(&anim, view.sel);
              view.status = "Biblioteca actualizada"; status_until = SDL_GetTicks() + 2500;
              break;
            case OPT_THEME:
              load_theme(&theme, &fonts);
              view.status = "Tema recargado"; status_until = SDL_GetTicks() + 2500;
              break;
            case OPT_HOME:
              launch_request("EXIT");
              running = 0;
              break;
          }
          apply_settings(&theme);
          apply_media(ren);
          save_settings();
        }
        fill_options(&view);
        continue;
      }

      switch (btn) {                                      /* ---- órbita ---- */
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT:  if (view.sel > 0) view.sel--; break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: if (view.sel < view.count - 1) view.sel++; break;
        case SDL_CONTROLLER_BUTTON_DPAD_UP:    /* 0.70: la Rueda gira con ↑↓ */
          if (VERTICAL_NAV(settings.layout) && view.sel > 0) view.sel--;
          break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
          if (VERTICAL_NAV(settings.layout) && view.sel < view.count - 1) view.sel++;
          break;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
          view.tab = (view.tab + (btn == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER ? 1 : CAT_COUNT - 1)) % CAT_COUNT;
          view.tabs_flash = SDL_GetTicks() + 2000;   /* con las pestañas ocultas, se ven 2 s */
          view.sel = 0;
          view.folder[0] = 0;
          build_view(&view);
          ui_anim_init(&anim, 0);
          break;
        case SDL_CONTROLLER_BUTTON_X:
          if (view.count && view.items[view.sel]->category != CAT_SYSTEM && !view.items[view.sel]->is_folder) {
            game_t *g = view.items[view.sel];
            g->fav = !g->fav;
            library_save_favorites(games, game_count);
            view.status = g->fav ? "Añadido a favoritos" : "Quitado de favoritos";
            status_until = SDL_GetTicks() + 2000;
            if (settings.sort == 1) {           /* mantener la selección tras reordenar */
              build_view(&view);
              for (int i = 0; i < view.count; i++) if (view.items[i] == g) view.sel = i;
              ui_anim_init(&anim, view.sel);
            }
          }
          break;
        case SDL_CONTROLLER_BUTTON_Y:
          load_theme(&theme, &fonts);
          view.status = "Tema recargado"; status_until = SDL_GetTicks() + 2000;
          break;
        case SDL_CONTROLLER_BUTTON_START:
          view.opts_open = 1; view.opts_cur = 0;
          fill_options(&view);
          break;
        case SDL_CONTROLLER_BUTTON_B:
          if (view.folder[0]) {                 /* salir de la carpeta */
            char name[24];
            snprintf(name, sizeof(name), "%s", view.folder);
            view.folder[0] = 0;
            build_view(&view);
            for (int i = 0; i < view.count; i++)
              if (view.items[i]->is_folder && !strcmp(view.items[i]->name, name)) view.sel = i;
            ui_anim_init(&anim, view.sel);
            break;
          }
          view.status = "Para salir de LauncherMount, mantén L2 + R2";  /* ○ ya no sale: se pulsa sin querer */
          status_until = SDL_GetTicks() + 2500;
          break;
        case SDL_CONTROLLER_BUTTON_A:
          if (view.count) {
            game_t *g = view.items[view.sel];
            if (g->is_folder) {                 /* entrar en la carpeta */
              snprintf(view.folder, sizeof(view.folder), "%s", g->name);
              view.sel = 0;
              build_view(&view);
              ui_anim_init(&anim, 0);
              break;
            }
            if (!strcmp(g->title_id, RESCAN_ID)) {
              view.opts_cur = OPT_RESCAN; view.opts_open = 1;   /* reutiliza la opción */
              fill_options(&view);
              SDL_Event ev = { 0 };
              ev.type = SDL_CONTROLLERBUTTONDOWN; ev.cbutton.button = SDL_CONTROLLER_BUTTON_A;
              SDL_PushEvent(&ev);
              break;
            }
            char req[300];
            if (!strcmp(g->title_id, HOME_ID)) snprintf(req, sizeof(req), "EXIT");
            else if (g->uri[0]) snprintf(req, sizeof(req), "URL %s", g->uri);   /* app web */
            else snprintf(req, sizeof(req), "%s", g->title_id);
            if (g->uri[0]) {                          /* app web: el navegador se abre encima */
              if (launch_request(req)) { view.status = "No se pudo escribir en /data/launchermount"; status_until = SDL_GetTicks() + 3000; }
              break;
            }
            if (strcmp(req, "EXIT")) {                /* para volver sin ver el menú de la PS5 */
              mkdir(LM_DIR "/cache", 0755);
              SDL_SaveBMP(canvas, LAST_FRAME);
              SDL_UpdateTexture(frame, NULL, canvas->pixels, canvas->pitch);
              tv_effect(screen, frame, 1);            /* apagado de televisor */
            }
            if (launch_request(req) == 0) running = 0;
            else { view.status = "No se pudo escribir en /data/launchermount"; status_until = SDL_GetTicks() + 3000; }
          }
          break;
      }
    }

    Uint32 now = SDL_GetTicks();
    float dt = (now - last) / 1000.0f;
    if (dt > 0.1f) dt = 0.1f;
    last = now;
    if (view.status && now > status_until) view.status = NULL;
    if (trig_l && trig_r) {                               /* salir: L2 + R2 durante 1 s */
      view.exit_hold += dt;
      if (view.exit_hold >= 1.0f) { launch_request("EXIT"); running = 0; }
    } else {
      view.exit_hold = 0;
    }
    if (now - info_at > 10000) { read_system_info(&view); info_at = now; }

#define T1(m) do { if (frames < 2) trace(m); } while (0)
    T1("bucle: eventos ok");
    ui_anim_update(&anim, view.sel, dt);
    T1("bucle: animacion ok");
    library_bg_update(ren, view.count ? view.items[anim.shown < view.count ? anim.shown : view.sel] : NULL, dt);
    T1("bucle: fondo ok");
    sound_update();
    {                                   /* 0.86: música del juego seleccionado */
      const game_t *cg = view.count && view.sel < view.count ? view.items[view.sel] : NULL;
      sound_game_preview(cg && !cg->is_folder ? cg->title_id : NULL, settings.gamesnd);
    }
    T1("bucle: sonido ok");
    view.hide_tabs = settings.hidetabs;
    view.hide_pad = settings.hidepad;
    view.hide_btns = settings.hidebtns;
    ui_draw(ren, &theme, &fonts, &view, &anim);
    T1("bucle: dibujo ok");

    SDL_UpdateTexture(frame, NULL, canvas->pixels, canvas->pitch);
    SDL_RenderClear(screen);
    SDL_RenderCopy(screen, frame, NULL, NULL);
    SDL_RenderPresent(screen);
    T1("bucle: pantalla ok");
    if (frames < 1) trace_heap("primera imagen");
    if (++frames % 300 == 0) { char m[64]; snprintf(m, sizeof m, "bucle: %lu imagenes", frames); trace(m); }
  }
  trace("bucle: fin (salida normal)");
#undef T1

  bg_shutdown();
  sound_shutdown();
  library_free(games, game_count);
  ui_fonts_close(&fonts);
  SDL_DestroyTexture(frame);
  SDL_DestroyRenderer(ren);
  SDL_FreeSurface(canvas);
  SDL_DestroyRenderer(screen);
  SDL_DestroyWindow(win);
  TTF_Quit();
  IMG_Quit();
  SDL_Quit();
  return 0;
}
