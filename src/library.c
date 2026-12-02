/* LauncherMount - escaneo de juegos instalados
 *
 * Los metadatos de cada juego instalado están en /user/appmeta/<TITLEID>/
 * (icon0.png y, según el juego, pic0.png/pic1.png y param.json).
 * Si no hay param.json allí, se prueba /user/app/<TITLEID>/sce_sys/param.json.
 * Comprueba estas rutas por FTP en tu consola: pueden variar según el firmware.
 */
#include "library.h"
#include "dds.h"
#include "gfx.h"
#include <SDL2/SDL_image.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#ifdef LM_NATIVE        /* 0.60: la app no puede leer /user; el agente lo copia aquí */
#define APPMETA "/data/launchermount/mirror/appmeta"
#define APPDIR  "/data/launchermount/mirror/app"
#else
#define APPMETA "/user/appmeta"
#define APPDIR  "/user/app"
#endif
#define COVERS  "/data/launchermount/covers"   /* carátulas: <TITLEID>.png o .jpg */
#define LOGOS   "/data/launchermount/logos"    /* logos oficiales: <TITLEID>.png */
#define FAVS    "/data/launchermount/favorites.txt"

static int exists(const char *p) {
  struct stat st;
  return stat(p, &st) == 0;
}

static char *read_file(const char *path, size_t max) {
  FILE *f = fopen(path, "rb");
  char *buf;
  size_t n;
  if (!f) return NULL;
  buf = malloc(max + 1);
  n = fread(buf, 1, max, f);
  buf[n] = 0;
  fclose(f);
  return buf;
}

/* Saca el primer "titleName" del param.json sin depender de una librería JSON.
 * Primero intenta el idioma español; si no, el primero que aparezca. */
static int json_title(const char *json, char *out, size_t outsz) {
  const char *langs[] = { "\"es-ES\"", "\"es-419\"", NULL };
  const char *p = NULL;
  for (int i = 0; langs[i] && !p; i++) {
    const char *l = strstr(json, langs[i]);
    if (l) p = strstr(l, "\"titleName\"");
  }
  if (!p) p = strstr(json, "\"titleName\"");
  if (!p) return -1;
  p = strchr(p + 11, ':');
  if (!p) return -1;
  p = strchr(p, '"');
  if (!p) return -1;
  p++;
  size_t i = 0;
  while (*p && *p != '"' && i + 1 < outsz) {
    if (*p == '\\' && p[1]) p++;
    out[i++] = *p++;
  }
  out[i] = 0;
  return i ? 0 : -1;
}

static SDL_Surface *load_surf(const char *path) {
  size_t n = strlen(path);
  if (!exists(path)) return NULL;
  if (n > 4 && !strcasecmp(path + n - 4, ".dds")) return dds_load_scaled(path, 1280);   /* 0.87 */
  return IMG_Load(path);
}

/* Crea la textura y libera la superficie. */
static SDL_Texture *to_tex(SDL_Renderer *r, SDL_Surface *s) {
  SDL_Texture *t;
  if (!s) return NULL;
  t = SDL_CreateTextureFromSurface(r, s);
  SDL_FreeSurface(s);
  if (t) SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
  return t;
}


/* Carga reducida: las imágenes 4K ocupan demasiada memoria de vídeo. */
/* Valor numérico o de texto de una clave de primer nivel de param.json. */
static long json_int(const char *json, const char *key, long def) {
  char pat[64];
  const char *p;
  snprintf(pat, sizeof(pat), "\"%s\"", key);
  if (!(p = strstr(json, pat)) || !(p = strchr(p + strlen(pat), ':'))) return def;
  return strtol(p + 1, NULL, 10);
}

static void json_str(const char *json, const char *key, char *out, size_t outsz) {
  char pat[64];
  const char *p;
  size_t i = 0;
  out[0] = 0;
  snprintf(pat, sizeof(pat), "\"%s\"", key);
  if (!(p = strstr(json, pat)) || !(p = strchr(p + strlen(pat), ':')) || !(p = strchr(p, '"'))) return;
  for (p++; *p && *p != '"' && i + 1 < outsz; p++) out[i++] = *p;
  out[i] = 0;
}

static SDL_Texture *load_small(SDL_Renderer *r, const char *path, int w, int h) {
  SDL_Surface *s = load_surf(path), *sm;
  if (!s) return NULL;
  (void)h;
  sm = s->w > w ? gfx_scaled(s, w, s->h * w / s->w) : NULL;   /* mantiene la proporción */
  if (sm) { SDL_FreeSurface(s); s = sm; }
  return to_tex(r, s);
}

#define ROUND_SIZE 160
#define DISC_SIZE  256
#define TILE_SIZE  240

static int is_title_id(const char *n) {
  /* 4 letras + 5 cifras; se excluyen las apps del sistema (NPXS) */
  if (strlen(n) != 9 || !strncmp(n, "NPXS", 4)) return 0;
  for (int i = 0; i < 4; i++) if (n[i] < 'A' || n[i] > 'Z') return 0;
  for (int i = 4; i < 9; i++) if (n[i] < '0' || n[i] > '9') return 0;
  return 1;
}

static int by_name(const void *a, const void *b) {
  return strcasecmp(((const game_t *)a)->name, ((const game_t *)b)->name);
}

static int already(const game_t *out, int n, const char *id) {
  for (int i = 0; i < n; i++) if (!strcmp(out[i].title_id, id)) return 1;
  return 0;
}

/* Añade un título si tiene icono. meta = carpeta con icon0/pic0/param.json
 * (appmeta/<ID> para juegos, app/<ID>/sce_sys para homebrew instalado). */
static int add_title(SDL_Renderer *r, game_t *g, const char *meta, const char *id, int homebrew) {
  char path[512];
  SDL_Surface *icon;
  char *json;

  snprintf(path, sizeof(path), "%s/icon0.png", meta);
  if (!(icon = load_surf(path))) return 0;

  memset(g, 0, sizeof(*g));
  g->art_lum = -1;
  snprintf(g->title_id, sizeof(g->title_id), "%.15s", id);
  g->round = to_tex(r, gfx_round(icon, ROUND_SIZE));
  g->disc  = to_tex(r, gfx_disc(icon, DISC_SIZE));
  {
    SDL_Surface *tl = gfx_rounded(icon, TILE_SIZE, TILE_SIZE * 54 / 240);
    g->tile = tl ? to_tex(r, tl) : NULL;
  }
  g->icon  = to_tex(r, icon);

  snprintf(path, sizeof(path), "%s/pic0.png", meta);
  if (!exists(path)) snprintf(path, sizeof(path), "%s/pic1.png", meta);
  if (!exists(path)) snprintf(path, sizeof(path), "%s/pic0.dds", meta);   /* 0.87: solo .dds (ProsperoEden) */
  if (!exists(path)) snprintf(path, sizeof(path), "%s/pic1.dds", meta);
  if (exists(path)) snprintf(g->art_path, sizeof(g->art_path), "%s", path);

  snprintf(path, sizeof(path), COVERS "/%s.png", id);
  if (!exists(path)) snprintf(path, sizeof(path), COVERS "/%s.jpg", id);
  g->cover = load_small(r, path, 520, 670);

  snprintf(path, sizeof(path), LOGOS "/%s.png", id);
  g->logo = load_small(r, path, 600, 0);

  snprintf(path, sizeof(path), "%s/param.json", meta);
  json = read_file(path, 256 * 1024);
  if (!json) {
    snprintf(path, sizeof(path), APPDIR "/%s/sce_sys/param.json", id);
    json = read_file(path, 256 * 1024);
  }
  if (!json || json_title(json, g->name, sizeof(g->name)))
    snprintf(g->name, sizeof(g->name), "%s", g->title_id); /* PS4: param.sfo, pendiente */
  if (homebrew) g->category = CAT_HOMEBREW;
  else g->category = (json && json_int(json, "applicationCategoryType", 0) != 0) ? CAT_APP : CAT_GAME;
  if (json) json_str(json, "contentVersion", g->version, sizeof(g->version));
  if (json) {                                  /* apps web (Homebrew Launcher, Payload Manager...) */
    char *w = g->uri;
    json_str(json, "deeplinkUri", g->uri, sizeof(g->uri));
    for (char *r = g->uri; *r; r++) if (!(r[0] == '\\' && r[1] == '/')) *w++ = *r;   /* "\/" -> "/" */
    *w = 0;
  }
  free(json);
  return 1;
}

int library_scan(SDL_Renderer *r, game_t *out, int max) {
  char meta[512];
  struct dirent *e;
  int n = 0;
  /* LM_APPMETA / LM_APPDIR permiten probar en el PC */
  const char *appmeta = getenv("LM_APPMETA") ? getenv("LM_APPMETA") : APPMETA;
  const char *appdir  = getenv("LM_APPDIR")  ? getenv("LM_APPDIR")  : APPDIR;
  DIR *d;

#ifdef LM_NATIVE
  {                                   /* 0.63: el índice que escribe el agente (list.txt) */
    char *list = read_file("/data/launchermount/mirror/list.txt", 64 * 1024), *line2, *tok, *sv;
    if (list) {
      line2 = strchr(list, '\n');
      if (line2) *line2++ = 0;
      for (tok = strtok_r(list, ";\r\n", &sv); tok && n < max; tok = strtok_r(NULL, ";\r\n", &sv)) {
        if (!is_title_id(tok) || !strcmp(tok, "AURA00001") || !strncmp(tok, "LMNT0000", 8)) continue;
        snprintf(meta, sizeof(meta), "%s/%s", appmeta, tok);
        n += add_title(r, &out[n], meta, tok, 0);
      }
      for (tok = line2 ? strtok_r(line2, ";\r\n", &sv) : NULL; tok && n < max; tok = strtok_r(NULL, ";\r\n", &sv)) {
        if (!is_title_id(tok) || already(out, n, tok) || !strcmp(tok, "AURA00001") || !strncmp(tok, "LMNT0000", 8)) continue;
        snprintf(meta, sizeof(meta), "%s/%s/sce_sys", appdir, tok);
        n += add_title(r, &out[n], meta, tok, 1);
      }
      free(list);
      qsort(out, n, sizeof(game_t), by_name);
      return n;
    }
  }
#endif
  /* 1. juegos instalados */
  if ((d = opendir(appmeta))) {
    while ((e = readdir(d)) && n < max) {
      if (!is_title_id(e->d_name) || !strcmp(e->d_name, "AURA00001") ||
          !strncmp(e->d_name, "LMNT0000", 8)) continue;    /* el icono de LauncherMount (PKG) */
      snprintf(meta, sizeof(meta), "%s/%s", appmeta, e->d_name);
      n += add_title(r, &out[n], meta, e->d_name, 0);
    }
    closedir(d);
  }
  /* 2. apps instaladas que no están en appmeta (homebrew: Payload Manager, etc.) */
  if ((d = opendir(appdir))) {
    while ((e = readdir(d)) && n < max) {
      if (!is_title_id(e->d_name) || already(out, n, e->d_name) ||
          !strcmp(e->d_name, "AURA00001") || !strncmp(e->d_name, "LMNT0000", 8)) continue;   /* el propio icono de LauncherMount */
      snprintf(meta, sizeof(meta), "%s/%s/sce_sys", appdir, e->d_name);
      n += add_title(r, &out[n], meta, e->d_name, 1);
    }
    closedir(d);
  }

  qsort(out, n, sizeof(game_t), by_name);
  return n;
}

/* ---------- fondo del juego visible ----------
 * El arte (pic0, imagen 4K de ~14 MB) se prepara en un hilo aparte para no
 * frenar la animación: se carga de la caché (BMP ya reducido) o, la primera vez,
 * del original, que se reduce y se guarda en la caché. Al llegar, el fondo
 * nuevo aparece con un fundido sobre el anterior.
 */
#define CACHE "/data/launchermount/cache"

static SDL_Thread *bg_thread;
static SDL_mutex  *bg_mtx;
static SDL_cond   *bg_cv;
static int         bg_quit;
/* petición (hilo principal -> hilo de carga) */
static int     want_new;
static game_t *want_g;
static char    want_path[256], want_id[16];
/* resultado (hilo de carga -> hilo principal) */
static int          done_ready, done_lum;
static game_t      *done_g;
static SDL_Surface *done_art, *done_blur;
/* lo que se dibuja */
static SDL_Texture *bg_cur, *bg_cur_blur, *bg_prev;
static game_t      *bg_owner;
static float        bg_fade = 1;

static int bg_worker(void *unused) {
  for (;;) {
    char path[256], id[16], cpath[320];
    game_t *g;
    SDL_LockMutex(bg_mtx);
    while (!want_new && !bg_quit) SDL_CondWait(bg_cv, bg_mtx);
    if (bg_quit) { SDL_UnlockMutex(bg_mtx); return 0; }
    g = want_g;
    memcpy(path, want_path, sizeof(path));
    memcpy(id, want_id, sizeof(id));
    want_new = 0;
    SDL_UnlockMutex(bg_mtx);

    SDL_Surface *art = NULL, *blur = NULL;
    int lum = -1;
    if (!path[0] && id[0]) {               /* 0.88: el espejo pudo terminar los fondos después de cargar */
      static const char *cand[] = { "pic0.png", "pic1.png", "pic0.dds", "pic1.dds" };
      for (int i = 0; i < 4 && !path[0]; i++) {
        char p2[256];
        snprintf(p2, sizeof(p2), APPMETA "/%s/%s", id, cand[i]);
        if (exists(p2)) snprintf(path, sizeof(path), "%s", p2);
      }
    }
    if (path[0]) {
      snprintf(cpath, sizeof(cpath), CACHE "/%s.bmp", id);
      if (!(art = load_surf(cpath)) && (art = load_surf(path))) {
        if (art->w > 1280) {
          SDL_Surface *sm = gfx_scaled(art, 1280, art->h * 1280 / art->w);
          if (sm) { SDL_FreeSurface(art); art = sm; }
        }
        mkdir(CACHE, 0755);
        SDL_SaveBMP(art, cpath);
      }
      if (art) { lum = gfx_luminance(art); blur = gfx_blur(art, 1280, 720); }
    }

    SDL_LockMutex(bg_mtx);
    if (want_new) {                         /* ya se pidió otro: se descarta */
      if (art) SDL_FreeSurface(art);
      if (blur) SDL_FreeSurface(blur);
    } else {
      if (done_art) SDL_FreeSurface(done_art);
      if (done_blur) SDL_FreeSurface(done_blur);
      done_g = g; done_art = art; done_blur = blur; done_lum = lum; done_ready = 1;
    }
    SDL_UnlockMutex(bg_mtx);
  }
}

void library_bg_update(SDL_Renderer *r, game_t *g, float dt) {
  static game_t *requested = (game_t *)-1;
  if (!bg_mtx) {
    bg_mtx = SDL_CreateMutex();
    bg_cv = SDL_CreateCond();
    bg_thread = SDL_CreateThread(bg_worker, "lm-bg", NULL);
  }
  if (g != requested) {
    requested = g;
    SDL_LockMutex(bg_mtx);
    want_g = g;
    snprintf(want_path, sizeof(want_path), "%s", g ? g->art_path : "");
    snprintf(want_id, sizeof(want_id), "%s", g ? g->title_id : "");
    want_new = 1;
    SDL_CondSignal(bg_cv);
    SDL_UnlockMutex(bg_mtx);
  }

  SDL_Surface *art = NULL, *blur = NULL;
  game_t *owner = NULL;
  int lum = -1, got = 0;
  SDL_LockMutex(bg_mtx);
  if (done_ready) {
    art = done_art; blur = done_blur; owner = done_g; lum = done_lum;
    done_art = done_blur = NULL; done_ready = 0; got = 1;
  }
  SDL_UnlockMutex(bg_mtx);

  if (got) {
    if (bg_prev) SDL_DestroyTexture(bg_prev);
    if (bg_cur_blur) SDL_DestroyTexture(bg_cur_blur);
    bg_prev = bg_cur;
    bg_cur = to_tex(r, art);
    bg_cur_blur = to_tex(r, blur);
    bg_owner = owner;
    if (owner == g && owner) owner->art_lum = lum;
    bg_fade = 0;
  }
  bg_fade += dt / 0.35f;
  if (bg_fade >= 1) {
    bg_fade = 1;
    if (bg_prev) { SDL_DestroyTexture(bg_prev); bg_prev = NULL; }
  }
}

/* Tras volver a escanear: los punteros a juegos antiguos dejan de valer. */
void library_bg_forget(void) {
  bg_owner = NULL;
  library_bg_update(NULL, NULL, 0);
}

SDL_Texture *library_bg_art(void)  { return bg_cur; }
SDL_Texture *library_bg_prev(void) { return bg_prev; }
SDL_Texture *library_bg_blur(void) { return bg_cur_blur; }
float        library_bg_fade(void) { return bg_fade; }
SDL_Texture *library_art_of(const game_t *g) { return g && g == bg_owner ? bg_cur : NULL; }

void library_load_favorites(game_t *games, int count) {
  char line[32];
  FILE *f = fopen(FAVS, "r");
  if (!f) return;
  while (fgets(line, sizeof(line), f)) {
    line[strcspn(line, "\r\n")] = 0;
    for (int i = 0; i < count; i++) if (!strcmp(games[i].title_id, line)) games[i].fav = 1;
  }
  fclose(f);
}

void library_save_favorites(const game_t *games, int count) {
  FILE *f = fopen(FAVS, "w");
  if (!f) return;
  for (int i = 0; i < count; i++) if (games[i].fav) fprintf(f, "%s\n", games[i].title_id);
  fclose(f);
}

void library_free(game_t *games, int count) {
  for (int i = 0; i < count; i++) {
    SDL_Texture *t[] = { games[i].icon, games[i].round, games[i].disc,
                         games[i].art, games[i].cover, games[i].logo, games[i].art_blur, games[i].tile };
    for (int k = 0; k < 8; k++) if (t[k]) SDL_DestroyTexture(t[k]);
  }
}
