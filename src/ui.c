/* LauncherMount - pantalla "Órbita"
 *
 * Coordenadas lógicas 1280x720. Todo se dibuja por software (ver main.c).
 * En la PS5 los rectángulos semitransparentes (SDL_RenderFillRect) no se
 * mezclan bien, así que las superficies translúcidas se pintan con líneas.
 *
 * Capas, de atrás adelante:
 *   fondo + arte tenue · elipses · juegos traseros · disco · estuche ·
 *   juegos delanteros · pestañas y estado · panel del juego · acciones ·
 *   mando animado · menú de Opciones (si está abierto)
 */
#include "ui.h"
#include "bg.h"
#include <SDL2/SDL_image.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define ORBIT_CX 640
#define ORBIT_CY 400
#define ORBIT_RX 500
#define ORBIT_RY 150
#define CASE_X 470
#define CASE_Y 150
#define CASE_W 216
#define CASE_H 280
#define DISC_D 236
#define DISC_Y 172

static const char *TAB_NAMES[CAT_COUNT] = { "Juegos", "Apps", "Homebrew", "Sistema" };

/* ---------- primitivas ---------- */

static void set_color(SDL_Renderer *r, SDL_Color c) {
  SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
}

static SDL_Color with_alpha(SDL_Color c, int a) {
  c.a = a < 0 ? 0 : a > 255 ? 255 : a;
  return c;
}

static SDL_Color mix(SDL_Color a, SDL_Color b, float t) {
  SDL_Color c;
  c.r = (Uint8)(a.r + (b.r - a.r) * t);
  c.g = (Uint8)(a.g + (b.g - a.g) * t);
  c.b = (Uint8)(a.b + (b.b - a.b) * t);
  c.a = (Uint8)(a.a + (b.a - a.a) * t);
  return c;
}

/* Rectángulo relleno con esquinas redondeadas, línea a línea. */
static void fill_rrect(SDL_Renderer *r, int x, int y, int w, int h, int rad, SDL_Color c) {
  if (w <= 0 || h <= 0) return;
  if (rad * 2 > h) rad = h / 2;
  if (rad * 2 > w) rad = w / 2;
  set_color(r, c);
  for (int dy = 0; dy < h; dy++) {
    int inset = 0;
    float d = -1;
    if (dy < rad) d = rad - dy - 0.5f;
    else if (dy >= h - rad) d = dy - (h - rad) + 0.5f;
    if (d >= 0) inset = (int)(rad - sqrtf((float)rad * rad - d * d) + 0.5f);
    SDL_RenderDrawLine(r, x + inset, y + dy, x + w - 1 - inset, y + dy);
  }
}

/* ---------- cristal (glass) ----------
 * Dentro de la forma se copia el fondo desenfocado (g_blur, en coordenadas de
 * pantalla), encima un tinte translúcido y un brillo; el borde es una línea clara.
 */
static SDL_Texture *g_blur;      /* arte desenfocado del juego visible, o NULL */
static int g_art_alpha;          /* opacidad del arte en el fondo (tema) */
static int g_glass_blur = 0;     /* desenfocar el fondo detrás del cristal */
static int g_glass_tint = 0;    /* oscurecido del cristal (theme glass_tint) */
static int g_glass_style = 0;   /* 0.69: 0-2 cristal, 3 sólido, 4 carbono, 5 metal, 6 neón, 7 holo, 8 CRT */
static SDL_Texture *g_pat[9];   /* trama de cada textura, a pantalla completa (se crea una vez) */

static int rrect_inset(int dy, int h, int rad) {
  float d = -1;
  if (dy < rad) d = rad - dy - 0.5f;
  else if (dy >= h - rad) d = dy - (h - rad) + 0.5f;
  return d >= 0 ? (int)(rad - sqrtf((float)rad * rad - d * d) + 0.5f) : 0;
}

static void outline_rrect(SDL_Renderer *r, int x, int y, int w, int h, int rad, SDL_Color c) {
  set_color(r, c);
  for (int dy = 0; dy < h; dy++) {
    int in = rrect_inset(dy, h, rad), nxt = dy + 1 < h ? rrect_inset(dy + 1, h, rad) : in;
    int prv = dy > 0 ? rrect_inset(dy - 1, h, rad) : in;
    if (dy == 0 || dy == h - 1) { SDL_RenderDrawLine(r, x + in, y + dy, x + w - 1 - in, y + dy); continue; }
    /* tramo de borde en cada lado: desde el inset de esta fila hasta el de la vecina */
    int a = in, b = (prv > nxt ? prv : nxt);
    if (b < a) b = a;
    SDL_RenderDrawLine(r, x + a, y + dy, x + b, y + dy);
    SDL_RenderDrawLine(r, x + w - 1 - b, y + dy, x + w - 1 - a, y + dy);
  }
}

/* ---------- liquid glass ----------
 * Lee los píxeles que ya hay detrás de la ventana y los vuelve a escribir:
 *   - lente: cerca del borde el fondo se toma desplazado hacia dentro (se curva)
 *   - más saturación y algo más de brillo, como un cristal grueso
 *   - borde iluminado (más arriba a la izquierda) y un brillo interior suave
 *   - dos reflejos: arriba a la izquierda y, más débil, abajo a la derecha
 */
static SDL_Texture *g_scratch;   /* textura 1280x720 para devolver los píxeles */

static float sdf_rrect(float px, float py, float w, float h, float rad, float *nx, float *ny) {
  float dx = fabsf(px - w / 2) - (w / 2 - rad), dy = fabsf(py - h / 2) - (h / 2 - rad);
  float sx = px < w / 2 ? -1.0f : 1.0f, sy = py < h / 2 ? -1.0f : 1.0f;
  if (dx > 0 && dy > 0) {
    float l = sqrtf(dx * dx + dy * dy);
    *nx = sx * dx / (l > 0 ? l : 1); *ny = sy * dy / (l > 0 ? l : 1);
    return l - rad;
  }
  if (dx > dy) { *nx = sx; *ny = 0; } else { *nx = 0; *ny = sy; }
  return (dx > dy ? dx : dy) - rad;
}

static void liquid(SDL_Renderer *r, int x, int y, int w, int h, int rad, float strength) {
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x + w > UI_W) w = UI_W - x;
  if (y + h > UI_H) h = UI_H - y;
  if (w <= 2 || h <= 2) return;
  if (rad * 2 > h) rad = h / 2;
  if (!g_scratch) {
    g_scratch = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, UI_W, UI_H);
    if (!g_scratch) return;
    SDL_SetTextureBlendMode(g_scratch, SDL_BLENDMODE_NONE);
  }
  SDL_Rect rect = { x, y, w, h };
  Uint32 *src = malloc((size_t)w * h * 4), *dst = malloc((size_t)w * h * 4);
  if (!src || !dst || SDL_RenderReadPixels(r, &rect, SDL_PIXELFORMAT_ARGB8888, src, w * 4)) {
    free(src); free(dst); return;
  }
  const float band = 18.0f, lens = 13.0f * strength, Lx = -0.55f, Ly = -0.83f;
  for (int py = 0; py < h; py++) {
    for (int px = 0; px < w; px++) {
      float nx, ny, d = -sdf_rrect(px + 0.5f, py + 0.5f, (float)w, (float)h, (float)rad, &nx, &ny);
      Uint32 c0 = src[py * w + px];
      if (d < 0) { dst[py * w + px] = c0; continue; }          /* fuera de la forma */
      int sx = px, sy = py;
      if (d < band) {                                           /* lente en el borde */
        float t = 1 - d / band, sh = t * t * lens;
        sx = (int)(px - nx * sh); sy = (int)(py - ny * sh);
        if (sx < 0) sx = 0; if (sx >= w) sx = w - 1;
        if (sy < 0) sy = 0; if (sy >= h) sy = h - 1;
      }
      Uint32 c = src[sy * w + sx];
      float cr = (c >> 16) & 0xFF, cg = (c >> 8) & 0xFF, cb = c & 0xFF;
      float lum = 0.299f * cr + 0.587f * cg + 0.114f * cb;      /* saturación y brillo */
      cr = (lum + (cr - lum) * 1.6f) * 1.06f + 6;
      cg = (lum + (cg - lum) * 1.6f) * 1.06f + 6;
      cb = (lum + (cb - lum) * 1.6f) * 1.06f + 6;

      float white = 0;
      float lit = nx * Lx + ny * Ly; if (lit < 0) lit = 0;      /* borde iluminado */
      if (d < 1.6f)      white += (0.22f + 0.62f * lit) * (1.6f - d) / 1.6f + 0.1f;
      else if (d < 3.2f) white += (0.08f + 0.22f * lit) * (3.2f - d) / 1.6f;
      if (d < 24)        white += 0.09f * (1 - d / 24);         /* brillo interior */
      float ex = (px - 0.18f * w) / (1.1f * w), ey = (py + 0.08f * h) / (0.55f * h);
      float e = ex * ex + ey * ey;
      if (e < 1) white += 0.30f * (1 - sqrtf(e));               /* reflejo grande */
      ex = (px - 0.92f * w) / (0.6f * w); ey = (py - 1.1f * h) / (0.4f * h);
      e = ex * ex + ey * ey;
      if (e < 1) white += 0.14f * (1 - sqrtf(e));               /* reflejo pequeño */
      float diag = ((float)px / w + (float)py / h) / 2;
      if (diag < 0.4f) white += 0.08f * (1 - diag / 0.4f);      /* veta diagonal */
      white *= strength;
      cr += (255 - cr) * white; cg += (255 - cg) * white; cb += (255 - cb) * white;
      if (cr > 255) cr = 255; if (cg > 255) cg = 255; if (cb > 255) cb = 255;
      if (cr < 0) cr = 0; if (cg < 0) cg = 0; if (cb < 0) cb = 0;
      dst[py * w + px] = 0xFF000000u | ((Uint32)cr << 16) | ((Uint32)cg << 8) | (Uint32)cb;
    }
  }
  SDL_UpdateTexture(g_scratch, &rect, dst, w * 4);
  SDL_RenderCopy(r, g_scratch, &rect, &rect);
  free(src); free(dst);
}

/* 0.69: trama de las texturas (blanco con alfa, o color en la holográfica) */
static SDL_Texture *pattern(SDL_Renderer *r, int style) {
  if (g_pat[style]) return g_pat[style];
  Uint32 *px = malloc((size_t)UI_W * UI_H * 4);
  if (!px) return NULL;
  unsigned seed = 12345;
  for (int y = 0; y < UI_H; y++) {
    int row_a = 0;
    if (style == 5) { seed = seed * 1103515245u + 12345u; row_a = 6 + (int)((seed >> 16) % 16); }
    for (int x = 0; x < UI_W; x++) {
      Uint32 a = 0, rgb = 0xFFFFFF;
      switch (style) {
        case 4: {                                   /* carbono: tejido 2x2 en diagonal */
          int cx = (x + y) / 4, cy = (x - y + 4096) / 4;
          int on = ((cx / 2) + (cy / 2)) & 1;
          a = on ? 22 : 6;
          if (((x + y) & 3) == 0) a += 8;
          break;
        }
        case 5: {                                   /* metal: vetas horizontales */
          seed = seed * 1103515245u + 12345u;
          a = (Uint32)(row_a + (int)((seed >> 16) % 6));
          break;
        }
        case 7: {                                   /* holográfico: arcoíris pastel en diagonal */
          float hh = (x * 0.55f + y * 0.9f) / 900.0f * 6.0f;
          hh -= 6.0f * (int)(hh / 6.0f);
          float f = hh - (int)hh, q = 1 - f;
          float cr, cg, cb;
          switch ((int)hh) {
            case 0: cr = 1; cg = f; cb = 0; break;
            case 1: cr = q; cg = 1; cb = 0; break;
            case 2: cr = 0; cg = 1; cb = f; break;
            case 3: cr = 0; cg = q; cb = 1; break;
            case 4: cr = f; cg = 0; cb = 1; break;
            default: cr = 1; cg = 0; cb = q; break;
          }
          rgb = ((Uint32)(160 + 95 * cr) << 16) | ((Uint32)(160 + 95 * cg) << 8) | (Uint32)(160 + 95 * cb);
          a = 46;
          break;
        }
        case 8:                                     /* CRT: una línea de cada 4 */
          a = (y & 3) == 0 ? 26 : ((y & 3) == 1 ? 8 : 0);
          break;
      }
      px[(size_t)y * UI_W + x] = (a << 24) | rgb;
    }
  }
  g_pat[style] = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, UI_W, UI_H);
  if (g_pat[style]) {
    SDL_UpdateTexture(g_pat[style], NULL, px, UI_W * 4);
    SDL_SetTextureBlendMode(g_pat[style], SDL_BLENDMODE_BLEND);
  }
  free(px);
  return g_pat[style];
}

static void copy_rows(SDL_Renderer *r, SDL_Texture *tex, int x, int y, int w, int h, int rad) {
  for (int dy = 0; dy < h; dy++) {
    int in = rrect_inset(dy, h, rad);
    SDL_Rect row = { x + in, y + dy, w - 2 * in, 1 };
    if (row.y < 0 || row.y >= UI_H || row.w <= 0) continue;
    SDL_RenderCopy(r, tex, &row, &row);
  }
}

static SDL_Color mixc(SDL_Color a, SDL_Color b, int t) {   /* t/255 de b sobre a */
  return (SDL_Color){ (Uint8)(a.r + (b.r - a.r) * t / 255), (Uint8)(a.g + (b.g - a.g) * t / 255),
                      (Uint8)(a.b + (b.b - a.b) * t / 255), 255 };
}

static void texture_panel(SDL_Renderer *r, const theme_t *t, int x, int y, int w, int h, int rad) {
  SDL_Color white = { 255, 255, 255, 255 };
  switch (g_glass_style) {
    case 3:                                           /* sólido */
      fill_rrect(r, x, y, w, h, rad, with_alpha(mixc(t->bg, white, 14), 248));
      outline_rrect(r, x, y, w, h, rad, with_alpha(t->text, 30));
      break;
    case 4:                                           /* carbono */
      fill_rrect(r, x, y, w, h, rad, with_alpha(mixc(t->bg, white, 10), 240));
      copy_rows(r, pattern(r, 4), x, y, w, h, rad);
      fill_rrect(r, x + rad / 2, y + 1, w - rad, 1, 0, with_alpha(t->text, 40));
      outline_rrect(r, x, y, w, h, rad, with_alpha(t->text, 34));
      break;
    case 5:                                           /* metal cepillado */
      fill_rrect(r, x, y, w, h, rad, (SDL_Color){ 0x3A, 0x3D, 0x46, 240 });
      copy_rows(r, pattern(r, 5), x, y, w, h, rad);
      fill_rrect(r, x, y, w, h / 2, rad, with_alpha(white, 10));         /* luz arriba */
      fill_rrect(r, x + rad / 2, y + 1, w - rad, 1, 0, with_alpha(white, 90));
      outline_rrect(r, x, y, w, h, rad, (SDL_Color){ 0x8A, 0x8E, 0x9A, 120 });
      break;
    case 6:                                           /* neón: borde del color de acento */
      fill_rrect(r, x, y, w, h, rad, with_alpha(t->bg, 200));
      for (int i = 6; i >= 1; i--)                    /* resplandor hacia dentro */
        outline_rrect(r, x + i, y + i, w - 2 * i, h - 2 * i, rad > i ? rad - i : 0, with_alpha(t->accent, 10 + (6 - i) * 4));
      outline_rrect(r, x, y, w, h, rad, with_alpha(t->accent, 255));
      outline_rrect(r, x + 1, y + 1, w - 2, h - 2, rad > 1 ? rad - 1 : 0, with_alpha(t->accent, 200));
      break;
    case 7:                                           /* holográfico */
      if (g_blur) copy_rows(r, g_blur, x, y, w, h, rad);
      fill_rrect(r, x, y, w, h, rad, with_alpha(t->bg, 110));
      copy_rows(r, pattern(r, 7), x, y, w, h, rad);
      fill_rrect(r, x + rad / 2, y + 1, w - rad, 1, 0, with_alpha(white, 110));
      outline_rrect(r, x, y, w, h, rad, with_alpha(white, 90));
      break;
    default:                                          /* 8: retro CRT */
      fill_rrect(r, x, y, w, h, rad, with_alpha(t->bg, 215));
      copy_rows(r, pattern(r, 8), x, y, w, h, rad);
      outline_rrect(r, x, y, w, h, rad, with_alpha(t->accent, 90));
      break;
  }
}

static void glass(SDL_Renderer *r, const theme_t *t, int x, int y, int w, int h, int rad) {
  if (!g_glass_blur) { liquid(r, x, y, w, h, rad, 1.0f); return; }
  if (rad * 2 > h) rad = h / 2;
  if (g_glass_style >= 3) { texture_panel(r, t, x, y, w, h, rad); return; }
  if (rad * 2 > h) rad = h / 2;
  if (g_blur && g_glass_blur) {
    for (int dy = 0; dy < h; dy++) {
      int in = rrect_inset(dy, h, rad);
      SDL_Rect row = { x + in, y + dy, w - 2 * in, 1 };
      if (row.y < 0 || row.y >= UI_H) continue;
      SDL_RenderCopy(r, g_blur, &row, &row);
    }
    /* tinte ligero: el cristal deja ver el fondo más claro que el resto */
    fill_rrect(r, x, y, w, h, rad, with_alpha(t->bg, g_glass_tint));
  } else if (g_glass_tint > 0) {
    fill_rrect(r, x, y, w, h, rad, with_alpha(t->bg, g_glass_tint));
  }
  fill_rrect(r, x, y, w, h, rad, with_alpha(t->text, 6));             /* velo claro */
  fill_rrect(r, x + rad / 2, y + 1, w - rad, 1, 0, with_alpha(t->text, 60)); /* brillo superior */
  outline_rrect(r, x, y, w, h, rad, with_alpha(t->text, 38));
}

static void fill_circle(SDL_Renderer *r, float cx, float cy, float rad, SDL_Color c) {
  int d = (int)(rad * 2);
  fill_rrect(r, (int)(cx - rad), (int)(cy - rad), d, d, d / 2, c);
}

static void ring(SDL_Renderer *r, float cx, float cy, float rad, SDL_Color c) {
  SDL_Point pts[180];
  for (int i = 0; i < 180; i++) {
    float a = i * 2 * (float)M_PI / 180;
    pts[i].x = (int)(cx + cosf(a) * rad);
    pts[i].y = (int)(cy + sinf(a) * rad);
  }
  set_color(r, c);
  SDL_RenderDrawPoints(r, pts, 180);
}

static void draw_ellipse(SDL_Renderer *r, int cx, int cy, int rx, int ry, SDL_Color c, int dashed) {
  SDL_Point pts[720];
  int n = 0;
  for (int i = 0; i < 720; i++) {
    if (dashed && (i / 6) % 2) continue;
    float a = i * (float)M_PI / 360.0f;
    pts[n].x = cx + (int)(cosf(a) * rx);
    pts[n].y = cy + (int)(sinf(a) * ry);
    n++;
  }
  set_color(r, c);
  SDL_RenderDrawPoints(r, pts, n);
}

static int g_text_alpha = 255;   /* opacidad del texto (fundidos de los diseños) */

static int text_w(TTF_Font *font, const char *s) {
  int w = 0, h = 0;
  if (font && s && *s) TTF_SizeUTF8(font, s, &w, &h);
  return w;
}

/* align 0 = izquierda, 1 = centro, 2 = derecha. Recorta a max_w si > 0. */
static int draw_text(SDL_Renderer *r, TTF_Font *font, const char *s,
                     int x, int y, SDL_Color c, int align, int max_w) {
  SDL_Surface *surf;
  SDL_Texture *tex;
  SDL_Rect src, dst;
  if (!font || !s || !*s) return 0;
  if (!(surf = TTF_RenderUTF8_Blended(font, s, c))) return 0;
  tex = SDL_CreateTextureFromSurface(r, surf);
  src.x = src.y = 0; src.w = dst.w = surf->w; src.h = dst.h = surf->h;
  SDL_FreeSurface(surf);
  if (!tex) return 0;
  if (max_w > 0 && dst.w > max_w) { src.w = dst.w = max_w; }
  dst.x = align == 1 ? x - dst.w / 2 : align == 2 ? x - dst.w : x;
  dst.y = y;
  if (c.r + c.g + c.b > 3 * 140) {          /* texto claro: sombra para leerse sobre el cristal */
    SDL_Rect sh = dst;
    sh.x += 1; sh.y += 1;
    SDL_SetTextureColorMod(tex, 0, 0, 0);
    SDL_SetTextureAlphaMod(tex, 150 * g_text_alpha / 255);
    SDL_RenderCopy(r, tex, &src, &sh);
    SDL_SetTextureColorMod(tex, 255, 255, 255);
  }
  SDL_SetTextureAlphaMod(tex, g_text_alpha);
  SDL_RenderCopy(r, tex, &src, &dst);
  SDL_DestroyTexture(tex);
  return dst.w;
}

/* Rellena dst con la textura sin deformarla (recorta lo que sobra). */
static void draw_cover(SDL_Renderer *r, SDL_Texture *t, SDL_Rect dst) {
  int tw, th;
  SDL_Rect src;
  SDL_QueryTexture(t, NULL, NULL, &tw, &th);
  float sa = (float)tw / th, da = (float)dst.w / dst.h;
  if (sa > da) { src.h = th; src.w = (int)(th * da); src.x = (tw - src.w) / 2; src.y = 0; }
  else         { src.w = tw; src.h = (int)(tw / da); src.y = (th - src.h) / 2; src.x = 0; }
  SDL_RenderCopy(r, t, &src, &dst);
}

/* Encaja la textura dentro de box sin recortar; devuelve el rectángulo usado. */
static SDL_Rect draw_fit(SDL_Renderer *r, SDL_Texture *t, SDL_Rect box) {
  int tw, th;
  SDL_Rect dst = box;
  SDL_QueryTexture(t, NULL, NULL, &tw, &th);
  float s = fminf((float)box.w / tw, (float)box.h / th);
  dst.w = (int)(tw * s);
  dst.h = (int)(th * s);
  dst.y = box.y + (box.h - dst.h) / 2;
  SDL_RenderCopy(r, t, NULL, &dst);
  return dst;
}

static float ease_out(float t) { return 1 - (1 - t) * (1 - t) * (1 - t); }

/* Símbolos de los botones dibujados con líneas (las fuentes no los traen). */
static void draw_glyph(SDL_Renderer *r, int btn, float cx, float cy, float s, SDL_Color c) {
  set_color(r, c);
  switch (btn) {
    case BTN_X:
      SDL_RenderDrawLineF(r, cx - s, cy - s, cx + s, cy + s);
      SDL_RenderDrawLineF(r, cx - s, cy + s, cx + s, cy - s);
      SDL_RenderDrawLineF(r, cx - s + 1, cy - s, cx + s + 1, cy + s);
      SDL_RenderDrawLineF(r, cx - s + 1, cy + s, cx + s + 1, cy - s);
      break;
    case BTN_SQ: {
      SDL_FRect q = { cx - s, cy - s, 2 * s, 2 * s };
      SDL_RenderDrawRectF(r, &q);
      break;
    }
    case BTN_TRI:
      SDL_RenderDrawLineF(r, cx, cy - s, cx + s, cy + s * 0.8f);
      SDL_RenderDrawLineF(r, cx + s, cy + s * 0.8f, cx - s, cy + s * 0.8f);
      SDL_RenderDrawLineF(r, cx - s, cy + s * 0.8f, cx, cy - s);
      break;
    case BTN_CIR:
      ring(r, cx, cy, s, c);
      ring(r, cx, cy, s - 0.7f, c);
      break;
    default: break;
  }
}

/* ---------- fuentes ---------- */

int ui_fonts_open(fonts_t *f, const theme_t *t) {
  float k = t->font_scale > 0.5f ? t->font_scale : 1.0f;
#define SZ(n) ((int)((n) * k + 0.5f))
  memset(f, 0, sizeof(*f));
  f->tiny  = TTF_OpenFont(t->font, SZ(12));
  f->small = TTF_OpenFont(t->font, SZ(14));
  f->body  = TTF_OpenFont(t->font, SZ(16));
  f->clock = TTF_OpenFont(t->font_bold, SZ(28));
  f->title = TTF_OpenFont(t->font_bold, SZ(34));
  if (!f->clock) f->clock = TTF_OpenFont(t->font, SZ(28));
  if (!f->title) f->title = TTF_OpenFont(t->font, SZ(34));
  f->hero      = TTF_OpenFont(t->font_bold, SZ(52));
  if (!f->hero) f->hero = TTF_OpenFont(t->font, SZ(52));
  if (t->font_synth_bold) {
    if (f->clock) TTF_SetFontStyle(f->clock, TTF_STYLE_BOLD);
    if (f->title) TTF_SetFontStyle(f->title, TTF_STYLE_BOLD);
    if (f->hero)  TTF_SetFontStyle(f->hero, TTF_STYLE_BOLD);
  }
#undef SZ
  f->serif_big = TTF_OpenFont(t->font_serif, 170);
  f->serif     = TTF_OpenFont(t->font_serif, 58);
  f->serif_mid = TTF_OpenFont(t->font_serif, 32);
  if (!f->serif_big) f->serif_big = TTF_OpenFont(t->font_bold, 150);
  if (!f->serif)     f->serif     = TTF_OpenFont(t->font_bold, 50);
  if (!f->serif_mid) f->serif_mid = TTF_OpenFont(t->font_bold, 28);
  return (f->small && f->body && f->tiny) ? 0 : -1;
}

void ui_fonts_close(fonts_t *f) {
  TTF_Font *all[] = { f->tiny, f->small, f->body, f->clock, f->title,
                      f->serif_big, f->serif, f->serif_mid, f->hero };
  for (int i = 0; i < 9; i++) if (all[i]) TTF_CloseFont(all[i]);
  memset(f, 0, sizeof(*f));
}

/* ---------- animación ---------- */

void ui_anim_init(anim_t *a, int sel) {
  float keep_idle = a->idle;
  memset(a, 0, sizeof(*a));
  a->scroll = sel;
  a->shown = sel;
  a->idle = keep_idle;
}

void ui_anim_press(anim_t *a, int btn) {
  if (btn >= 0 && btn < BTN_COUNT) a->press[btn] = 1;
  a->idle = 0;
  a->demo = 0;
}

void ui_anim_update(anim_t *a, int sel, float dt) {
  static const int demo_seq[] = { BTN_X, BTN_SQ, BTN_TRI, BTN_OPT, BTN_CIR, BTN_L1 };
  float k = dt * 9.0f;
  a->scroll += (sel - a->scroll) * (k > 1 ? 1 : k);

  if (sel != a->shown) a->closing = 1;
  if (a->closing) {
    a->disc -= dt * 7.0f;
    if (a->disc <= 0) { a->disc = 0; a->shown = sel; a->closing = 0; }
  } else if (a->disc < 1) {
    a->disc += dt * 2.5f;
    if (a->disc > 1) a->disc = 1;
  }
  a->spin += dt * (a->disc >= 1 ? 18.0f : 240.0f);
  if (a->spin >= 360) a->spin -= 360;

  for (int i = 0; i < BTN_COUNT; i++) {
    a->press[i] -= dt * 2.2f;
    if (a->press[i] < 0) a->press[i] = 0;
  }

  /* sin tocar el mando 6 s: los botones se pulsan solos, uno cada 1,2 s */
  a->idle += dt;
  if (a->idle > 6.0f) {
    float before = a->demo;
    a->demo += dt;
    int slot_before = (int)(before / 1.2f), slot_now = (int)(a->demo / 1.2f);
    if (before == 0 || slot_now != slot_before) {
      int b = demo_seq[slot_now % 6];
      a->press[b] = 1;
      if (b == BTN_L1) a->press[BTN_R1] = 1;
    }
  }
}

/* ---------- órbita ---------- */

typedef struct { int idx; float x, y, size, depth; } planet_t;

static int by_depth(const void *a, const void *b) {
  float d = ((const planet_t *)a)->depth - ((const planet_t *)b)->depth;
  return d < 0 ? -1 : d > 0;
}

static int layout_orbit(const theme_t *t, int count, float scroll, planet_t *out) {
  int n = 0, half = t->orbit_count / 2;
  for (int i = 0; i < count && n < 16; i++) {
    float k = i - scroll;
    if (k < -half - 0.5f || k > half + 0.5f) continue;
    float a = (float)M_PI / 2 - k * 2 * (float)M_PI / t->orbit_count; /* el siguiente, a la derecha */
    float depth = (sinf(a) + 1) / 2;
    out[n].idx = i;
    out[n].depth = depth;
    out[n].size = t->planet_min + depth * (t->planet_max - t->planet_min);
    out[n].x = ORBIT_CX + cosf(a) * ORBIT_RX;
    out[n].y = ORBIT_CY + sinf(a) * ORBIT_RY;
    n++;
  }
  qsort(out, n, sizeof(planet_t), by_depth);
  return n;
}

static void draw_planet(SDL_Renderer *r, const theme_t *t, const game_t *g,
                        const planet_t *p, int selected) {
  float rad = p->size / 2;
  if (selected) {
    fill_circle(r, p->x, p->y, rad + 30, with_alpha(t->accent, 22));
    fill_circle(r, p->x, p->y, rad + 7, t->accent);
    fill_circle(r, p->x, p->y, rad + 4, t->bg);
  }
  SDL_Rect dst = { (int)(p->x - rad), (int)(p->y - rad), (int)p->size, (int)p->size };
  if (g->round) SDL_RenderCopy(r, g->round, NULL, &dst);
  else fill_circle(r, p->x, p->y, rad, t->line);
  if (g->fav) fill_circle(r, p->x + rad * 0.72f, p->y - rad * 0.72f, 5, t->accent);
  if (!selected && p->depth < 0.95f)
    fill_circle(r, p->x, p->y, rad, with_alpha(t->bg, (int)(170 * (1 - p->depth))));
}

/* ---------- estuche y disco ---------- */

static void draw_disc(SDL_Renderer *r, const theme_t *t, const game_t *g, const anim_t *a) {
  if (!g->disc) return;
  int x = CASE_X + CASE_W + (int)(t->disc_out * ease_out(a->disc)) - DISC_D;
  SDL_Rect dst = { x, DISC_Y, DISC_D, DISC_D };
  fill_circle(r, x + DISC_D / 2.0f + 6, DISC_Y + DISC_D / 2.0f + 10, DISC_D / 2.0f,
              with_alpha(t->bg, 140));
  SDL_RenderCopyEx(r, g->disc, NULL, &dst, a->spin, NULL, SDL_FLIP_NONE);
}

/* Estuche de plástico: azul translúcido o negro. En automático, negro si el
 * arte del juego es claro (para que la caja no se pierda) y azul si es oscuro. */
static void draw_case(SDL_Renderer *r, const theme_t *t, const game_t *g) {
  int black = t->case_mode == 2 || (t->case_mode == 0 && g->art_lum > 135);
  SDL_Color top  = black ? (SDL_Color){ 0x26, 0x24, 0x2C, 0xFF } : (SDL_Color){ 0x2F, 0x6B, 0xD6, 0xFF };
  SDL_Color bot  = black ? (SDL_Color){ 0x0E, 0x0D, 0x12, 0xFF } : (SDL_Color){ 0x1D, 0x4F, 0xB0, 0xFF };
  SDL_Color edge = black ? (SDL_Color){ 0x4A, 0x47, 0x56, 0xFF } : (SDL_Color){ 0x5B, 0x8C, 0xEB, 0xFF };
  SDL_Color white = { 255, 255, 255, 255 };
  int x = CASE_X, y = CASE_Y, w = CASE_W, h = CASE_H, rad = 10;

  fill_rrect(r, x + 8, y + 16, w, h, rad, with_alpha(t->bg, 140));          /* sombra */
  fill_rrect(r, x - 1, y - 1, w + 2, h + 2, rad + 1, edge);                  /* canto */
  for (int dy = 0; dy < h; dy++) {                                           /* cuerpo con degradado */
    int in = rrect_inset(dy, h, rad);
    set_color(r, mix(top, bot, (float)dy / h));
    SDL_RenderDrawLine(r, x + in, y + dy, x + w - 1 - in, y + dy);
  }
  for (int i = 0; i < 12; i++)                                               /* brillo del lomo */
    fill_rrect(r, x + i, y + 2, 1, h - 4, 0, with_alpha(white, 70 - i * 6));
  fill_rrect(r, x + w - 2, y + 56, 4, 22, 2, edge);                          /* clips */
  fill_rrect(r, x + w - 2, y + h - 78, 4, 22, 2, edge);

  SDL_Rect art = { x + 16, y + 7, w - 23, h - 14 };                          /* portada completa */
  if (g->cover)     draw_cover(r, g->cover, art);
  else if (library_art_of(g)) draw_cover(r, library_art_of(g), art);
  else if (g->icon) draw_cover(r, g->icon, art);

  for (int i = 0; i < 60; i++) {                                             /* reflejo diagonal */
    int a = 34 - i / 2;
    if (a <= 0) break;
    SDL_SetRenderDrawColor(r, 255, 255, 255, a);
    SDL_RenderDrawLine(r, art.x + i, art.y, art.x, art.y + i);
  }
  fill_rrect(r, x + rad, y, w - 2 * rad, 1, 0, with_alpha(white, 140));      /* canto superior */
  fill_rrect(r, x + rad, y + h - 1, w - 2 * rad, 1, 0, with_alpha(t->bg, 160));
}

/* ---------- centro para Apps, Homebrew y Sistema ----------
 * En vez de estuche y disco: el icono grande con brillo de cristal o, en
 * Sistema, una placa de cristal con un icono de línea en el color de acento. */
#define TILE_D  240
#define TILE_CX 640
#define TILE_CY 270

static void stroke(SDL_Renderer *r, float x0, float y0, float x1, float y1, float w, SDL_Color c) {
  float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
  int n = (int)(len / 1.5f) + 1;
  for (int i = 0; i <= n; i++)
    fill_circle(r, x0 + dx * i / n, y0 + dy * i / n, w / 2, c);
}

static void icon_home(SDL_Renderer *r, float cx, float cy, float s, SDL_Color c) {
  float w = 9 * s;
  stroke(r, cx - 43 * s, cy - 3 * s, cx, cy - 39 * s, w, c);
  stroke(r, cx, cy - 39 * s, cx + 43 * s, cy - 3 * s, w, c);
  stroke(r, cx - 31 * s, cy - 9 * s, cx - 31 * s, cy + 39 * s, w, c);
  stroke(r, cx + 31 * s, cy - 9 * s, cx + 31 * s, cy + 39 * s, w, c);
  stroke(r, cx - 31 * s, cy + 39 * s, cx + 31 * s, cy + 39 * s, w, c);
  fill_rrect(r, (int)(cx - 9 * s), (int)(cy + 11 * s), (int)(18 * s), (int)(28 * s), (int)(3 * s), c);
}

static void icon_rescan(SDL_Renderer *r, float cx, float cy, float s, SDL_Color c) {
  float R = 38 * s, w = 9 * s;
  for (int half = 0; half < 2; half++) {          /* dos arcos con punta de flecha */
    float a0 = half ? 3.6f : 0.46f, a1 = a0 + 2.45f;
    float px = cx + cosf(a0) * R, py = cy + sinf(a0) * R;
    for (int i = 1; i <= 24; i++) {
      float a = a0 + (a1 - a0) * i / 24;
      float x = cx + cosf(a) * R, y = cy + sinf(a) * R;
      stroke(r, px, py, x, y, w, c);
      px = x; py = y;
    }
    float tx = -sinf(a1), ty = cosf(a1);           /* dirección de avance */
    float nx = cosf(a1), ny = sinf(a1);
    stroke(r, px, py, px - tx * 16 * s + nx * 14 * s, py - ty * 16 * s + ny * 14 * s, w, c);
    stroke(r, px, py, px - tx * 16 * s - nx * 14 * s, py - ty * 16 * s - ny * 14 * s, w, c);
  }
}

static void draw_tile(SDL_Renderer *r, const theme_t *t, const game_t *g, const anim_t *a,
                      int cx, int cy, int size) {
  float e = ease_out(a->disc);
  int d = (int)(size * (0.86f + 0.14f * e));
  int x = cx - d / 2, y = cy - d / 2, rad = d * 54 / TILE_D;
  SDL_Color white = { 255, 255, 255, 255 };
  if (e <= 0.02f) return;

  if (g->category == CAT_SYSTEM) {
    glass(r, t, x, y, d, d, rad);
    float s = d / 240.0f;
    if (!strcmp(g->title_id, "RESCAN")) icon_rescan(r, cx, cy, s * 1.1f, t->accent);
    else                                icon_home(r, cx, cy + 4 * s, s * 1.1f, t->accent);
    return;
  }

  fill_rrect(r, x + 8, y + 18, d, d, rad, with_alpha(t->bg, (int)(150 * e)));     /* sombra */
  SDL_Texture *tex = g->tile ? g->tile : g->icon;
  if (tex) {
    SDL_Rect dst = { x, y, d, d };
    SDL_SetTextureAlphaMod(tex, (Uint8)(255 * e));
    SDL_RenderCopy(r, tex, NULL, &dst);
    SDL_SetTextureAlphaMod(tex, 255);
  }
  for (int i = 0; i < 70; i++) {                                                  /* reflejo */
    int al = (int)((40 - i / 2) * e);
    if (al <= 0) break;
    int in = i < rad ? rad - (int)sqrtf((float)(rad * rad - (rad - i) * (rad - i))) : 0;
    SDL_SetRenderDrawColor(r, 255, 255, 255, al);
    SDL_RenderDrawLine(r, x + i, y + in, x + in, y + i);
  }
  fill_rrect(r, x + rad, y + 1, d - 2 * rad, 2, 0, with_alpha(white, (int)(150 * e))); /* canto */
  outline_rrect(r, x, y, d, d, rad, with_alpha(white, (int)(60 * e)));
}

/* ---------- barra superior ---------- */

static void draw_tabs(SDL_Renderer *r, const theme_t *t, const fonts_t *f, const view_t *v,
                      const anim_t *a) {
  int x = 48, y = 26, h = 44, pad = 5, total = 0;
  int w[CAT_COUNT];
  int lw = text_w(f->tiny, "L1") + 20;
  for (int i = 0; i < CAT_COUNT; i++) { w[i] = text_w(f->body, TAB_NAMES[i]) + 36; total += w[i]; }
  total += lw * 2 + pad * (CAT_COUNT + 1);

  glass(r, t, x, y, total, h, h / 2);
  draw_text(r, f->tiny, "L1", x + lw / 2 + pad, y + 15,
            mix(t->text_dim, t->accent, a->press[BTN_L1]), 1, 0);
  int cx = x + lw + pad;
  for (int i = 0; i < CAT_COUNT; i++) {
    if (i == v->tab) {
      if (!g_glass_blur) {
        liquid(r, cx, y + pad, w[i], h - pad * 2, (h - pad * 2) / 2, 0.8f);
        fill_rrect(r, cx, y + pad, w[i], h - pad * 2, (h - pad * 2) / 2, with_alpha(t->accent, 80));
      } else {
        fill_rrect(r, cx, y + pad, w[i], h - pad * 2, (h - pad * 2) / 2, t->accent);
      }
    }
    draw_text(r, f->body, TAB_NAMES[i], cx + w[i] / 2, y + 12,
              i == v->tab && g_glass_blur ? t->bg : (v->tab_counts[i] || i == v->tab ? t->text : t->text_dim), 1, 0);
    cx += w[i] + pad;
  }
  draw_text(r, f->tiny, "R1", cx + lw / 2, y + 15,
            mix(t->text_dim, t->accent, a->press[BTN_R1]), 1, 0);
}

static void draw_status(SDL_Renderer *r, const theme_t *t, const fonts_t *f, const view_t *v) {
  static const char *dias[] = { "domingo", "lunes", "martes", "miércoles", "jueves", "viernes", "sábado" };
  static const char *meses[] = { "ene", "feb", "mar", "abr", "may", "jun", "jul", "ago", "sep", "oct", "nov", "dic" };
  char clock[8], date[40];
  time_t now = time(NULL);
  struct tm *lt = localtime(&now);
  snprintf(clock, sizeof(clock), "%02d:%02d", lt ? lt->tm_hour : 0, lt ? lt->tm_min : 0);
  snprintf(date, sizeof(date), "%s %d %s", lt ? dias[lt->tm_wday] : "", lt ? lt->tm_mday : 0,
           lt ? meses[lt->tm_mon] : "");

  int right = UI_W - 48;
  draw_text(r, f->clock, clock, right, 24, t->text, 2, 0);
  draw_text(r, f->tiny, date, right, 58, t->text_dim, 2, 0);
  int x = right - text_w(f->clock, clock) - 24;
  if (v->free_space[0]) x -= draw_text(r, f->small, v->free_space, x, 34, t->text_dim, 2, 0) + 22;
  if (v->ip[0]) draw_text(r, f->small, v->ip, x, 34, t->text_dim, 2, 0);
}

/* ---------- panel del juego ---------- */

static void draw_info(SDL_Renderer *r, const theme_t *t, const fonts_t *f, const game_t *g) {
  static const char *cat_names[] = { "Juego", "App", "Homebrew", "Sistema" };
  int x = 48, y = 100;

  if (g->logo) {
    SDL_Rect box = { x, y, 330, 78 };
    draw_fit(r, g->logo, box);
    y += 88;
    draw_text(r, f->small, g->name, x, y, t->text_dim, 0, 330);
    y += 26;
  } else {
    draw_text(r, f->title, g->name, x, y + 10, t->text, 0, 330);
    y += 62;
  }

  const char *labels[] = { "ID", "VERSIÓN", "TIPO", "ESTADO" };
  const char *values[] = { g->title_id, g->version[0] ? g->version : "—",
                           cat_names[g->category], g->fav ? "Favorito" : "—" };
  for (int i = 0; i < 4; i++) {
    int cx = x + (i % 2) * 165, cy = y + (i / 2) * 44;
    draw_text(r, f->tiny, labels[i], cx, cy, t->text_dim, 0, 0);
    draw_text(r, f->body, values[i], cx, cy + 16, i == 3 && g->fav ? t->accent : t->text, 0, 160);
  }
}

/* ---------- mando animado ---------- */

/* Carcasa del mando (diseño propio, el mismo SVG que la maqueta). Los botones
 * que se animan (L1/R1, OPTIONS y los cuatro de acción) se dibujan aparte. */
static const char PAD_SVG[] =
  "<svg xmlns='http://www.w3.org/2000/svg' width='170' height='100' viewBox='0 0 170 100'>"
  "<defs><linearGradient id='s' x1='0' y1='0' x2='0' y2='1'><stop offset='0' stop-color='#4A4656'/>"
  "<stop offset='1' stop-color='#1C1A24'/></linearGradient>"
  "<linearGradient id='k' x1='0' y1='0' x2='0' y2='1'><stop offset='0' stop-color='#3C3848'/>"
  "<stop offset='1' stop-color='#25222E'/></linearGradient></defs>"
  "<path d='M38 14 C58 10 112 10 132 14 C152 18 162 34 166 58 C170 82 160 96 146 94 C134 92 128 80 120 72 "
  "L50 72 C42 80 36 92 24 94 C10 96 0 82 4 58 C8 34 18 18 38 14 Z' fill='url(#s)' stroke='#8E8A99' stroke-width='1'/>"
  "<path d='M40 18 C62 15 108 15 130 18' fill='none' stroke='#A9A5B4' stroke-width='1.2' stroke-linecap='round'/>"
  "<g fill='url(#k)' stroke='#55515F' stroke-width='0.6'>"
  "<rect x='36' y='31' width='9' height='11' rx='2.5'/><rect x='36' y='52' width='9' height='11' rx='2.5'/>"
  "<rect x='24' y='42.5' width='11' height='9' rx='2.5'/><rect x='46' y='42.5' width='11' height='9' rx='2.5'/></g>"
  "<circle cx='66' cy='70' r='11' fill='#14121A' stroke='#4F4B5A'/><circle cx='66' cy='70' r='6.5' fill='#2B2834'/>"
  "<circle cx='104' cy='70' r='11' fill='#14121A' stroke='#4F4B5A'/><circle cx='104' cy='70' r='6.5' fill='#2B2834'/>"
  "</svg>";

static SDL_Texture *g_pad;

static SDL_Texture *pad_texture(SDL_Renderer *r) {
  if (!g_pad) {
    SDL_RWops *rw = SDL_RWFromConstMem(PAD_SVG, (int)sizeof(PAD_SVG) - 1);
    SDL_Surface *s = rw ? IMG_LoadSizedSVG_RW(rw, 340, 200) : NULL;
    if (rw) SDL_RWclose(rw);
    if (s) {
      g_pad = SDL_CreateTextureFromSurface(r, s);
      if (g_pad) SDL_SetTextureBlendMode(g_pad, SDL_BLENDMODE_BLEND);
      SDL_FreeSurface(s);
    }
  }
  return g_pad;
}

static void controller_button(SDL_Renderer *r, const theme_t *t, int btn, float cx, float cy,
                              float rad, float p) {
  SDL_Color top = { 0x3C, 0x38, 0x48, 0xFF }, rim = { 0x55, 0x51, 0x5F, 0xFF };
  float rr = rad * (1 - 0.2f * (p > 0.85f ? (1 - p) / 0.15f : p / 0.85f) * (p > 0));
  if (p > 0) fill_circle(r, cx, cy, rad + 6 * p, with_alpha(t->accent, (int)(90 * p)));
  fill_circle(r, cx, cy, rr + 0.8f, mix(rim, t->accent, p));
  fill_circle(r, cx, cy, rr, mix(top, t->accent, p));
  draw_glyph(r, btn, cx, cy, rr * 0.45f, p > 0.5f ? t->bg : t->text);
}

static void draw_controller(SDL_Renderer *r, const theme_t *t, const fonts_t *f, const anim_t *a) {
  SDL_Color key = { 0x3C, 0x38, 0x48, 0xFF }, opt = { 0x5A, 0x56, 0x68, 0xFF };
  int bw = 470, bh = 112, bx = UI_W - 48 - bw, by = UI_H - 24 - bh;
  float ox = bx + 14, oy = by + 6;

  glass(r, t, bx, by, bw, bh, 26);

  /* L1 / R1 (detrás de la carcasa; suben un poco al pulsarlos) */
  fill_rrect(r, (int)ox + 24, (int)oy + 6 - (int)(2 * a->press[BTN_L1]), 34, 10, 5,
             mix(key, t->accent, a->press[BTN_L1]));
  fill_rrect(r, (int)ox + 112, (int)oy + 6 - (int)(2 * a->press[BTN_R1]), 34, 10, 5,
             mix(key, t->accent, a->press[BTN_R1]));
  SDL_Texture *pad = pad_texture(r);
  if (pad) { SDL_Rect dst = { (int)ox, (int)oy, 170, 100 }; SDL_RenderCopy(r, pad, NULL, &dst); }
  fill_rrect(r, (int)ox + 108, (int)oy + 26, 12, 5, 2, mix(opt, t->accent, a->press[BTN_OPT]));
  controller_button(r, t, BTN_TRI, ox + 134, oy + 32, 7.5f, a->press[BTN_TRI]);
  controller_button(r, t, BTN_CIR, ox + 147, oy + 45, 7.5f, a->press[BTN_CIR]);
  controller_button(r, t, BTN_X,   ox + 134, oy + 58, 7.5f, a->press[BTN_X]);
  controller_button(r, t, BTN_SQ,  ox + 121, oy + 45, 7.5f, a->press[BTN_SQ]);

  /* leyenda: 2 columnas x 3 filas */
  static const int btns[] = { BTN_X, BTN_SQ, BTN_TRI, BTN_OPT, BTN_CIR, BTN_L1 };
  static const char *labels[] = { "Jugar", "Favorito", "Recargar tema", "Opciones", "Atrás", "Pestaña" };
  for (int i = 0; i < 6; i++) {
    int lx = bx + 200 + (i % 2) * 130, ly = by + 16 + (i / 2) * 28;
    float p = a->press[btns[i]];
    if (btns[i] == BTN_L1 && a->press[BTN_R1] > p) p = a->press[BTN_R1];
    if (p > 0) fill_rrect(r, lx - 6, ly - 3, 126, 25, 7, with_alpha(t->accent, (int)(55 * p)));
    SDL_Color c = mix(t->text, t->accent, p);
    if (btns[i] == BTN_OPT) draw_text(r, f->tiny, "OPT", lx, ly + 3, c, 0, 0);
    else if (btns[i] == BTN_L1) draw_text(r, f->tiny, "L1/R1", lx, ly + 3, c, 0, 0);
    else draw_glyph(r, btns[i], lx + 8, ly + 10, 4.5f, c);
    draw_text(r, f->small, labels[i], lx + (btns[i] == BTN_L1 ? 40 : btns[i] == BTN_OPT ? 30 : 22),
              ly + 1, c, 0, 0);
  }
}

/* ---------- menú de Opciones ---------- */

static void draw_options(SDL_Renderer *r, const theme_t *t, const fonts_t *f, const view_t *v) {
  int x = UI_W - 460, w = 460;
  fill_rrect(r, 0, 0, UI_W, UI_H, 0, with_alpha(t->bg, 160));
  glass(r, t, x + 16, 16, w - 32, UI_H - 32, 22);
  x += 16; w -= 32;

  draw_text(r, f->title, v->opts_title ? v->opts_title : "Opciones", x + 32, 34, t->text, 0, 0);
  draw_text(r, f->tiny, v->opts_title ? "O volver" : "O para cerrar", x + w - 32, 50, t->text_dim, 2, 0);

  int y = 104, vis = v->opts_n < 11 ? v->opts_n : 11;   /* como mucho 11 filas: se desplaza */
  int step = vis ? (UI_H - 90 - y) / vis : 58;
  if (step > 58) step = 58;
  int rh = step - 8, ty = (rh - 18) / 2;
  int first = v->opts_cur - vis / 2;
  if (first > v->opts_n - vis) first = v->opts_n - vis;
  if (first < 0) first = 0;
  if (first > 0) draw_text(r, f->tiny, "▲", x + w / 2, 86, t->text_dim, 1, 0);
  if (first + vis < v->opts_n) draw_text(r, f->tiny, "▼", x + w / 2, y + vis * step - 4, t->text_dim, 1, 0);
  for (int i = first; i < first + vis; i++) {
    int cur = i == v->opts_cur;
    if (!g_glass_blur) {                         /* cada fila es una lámina de cristal */
      liquid(r, x + 28, y, w - 56, rh, 14, cur ? 0.9f : 0.55f);
      if (cur) {
        fill_rrect(r, x + 28, y, w - 56, rh, 14, with_alpha(t->accent, 70));
        outline_rrect(r, x + 28, y, w - 56, rh, 14, t->accent);
      }
    } else if (cur) {
      fill_rrect(r, x + 28, y, w - 56, rh, 10, with_alpha(t->bg, 40 + g_glass_tint));
      fill_rrect(r, x + 28, y, w - 56, rh, 10, with_alpha(t->accent, 40));
      outline_rrect(r, x + 28, y, w - 56, rh, 10, t->accent);
      outline_rrect(r, x + 29, y + 1, w - 58, rh - 2, 9, t->accent);
    } else {
      fill_rrect(r, x + 28, y, w - 56, rh, 10, with_alpha(t->bg, 25 + g_glass_tint));
    }
    draw_text(r, f->body, v->opts[i].label, x + 44, y + ty, t->text, 0, 200);
    if (v->opts[i].value[0] == '\x01') {        /* 0.90: volumen como barra de 10 segmentos */
      int lv = v->opts[i].value[1] - '0';
      SDL_Color tc = cur && g_glass_blur ? t->accent : t->text;
      int right = x + w - 44, cy = y + rh / 2;
      int gt = text_w(f->small, "›");
      draw_text(r, f->small, "›", right, y + ty + 1, tc, 2, 0);
      int bw = 190, sg = 10, gap = 4, sw = (bw - gap * (sg - 1)) / sg;
      int bx = right - gt - 12 - bw, base = cy + 10;
      for (int k = 0; k < sg; k++) {
        int hh = 7 + k * 13 / 9, sx = bx + k * (sw + gap);
        if (k < lv) fill_rrect(r, sx, base - hh, sw, hh, 2, t->accent);
        else outline_rrect(r, sx, base - hh, sw, hh, 2, with_alpha(t->text, 150));
      }
      draw_text(r, f->small, "‹", bx - 12, y + ty + 1, tc, 2, 0);
      char pc[16];
      if (lv) snprintf(pc, sizeof(pc), "%d%%", lv * 10); else snprintf(pc, sizeof(pc), "Silencio");
      draw_text(r, f->tiny, pc, bx - 12 - text_w(f->small, "‹") - 12, y + ty + 4, t->text_dim, 2, 0);
    } else if (v->opts[i].value[0])
      draw_text(r, f->small, v->opts[i].value, x + w - 44, y + ty + 1,
                cur && g_glass_blur ? t->accent : t->text, 2, 200);
    y += step;
  }

  char foot[80];
  snprintf(foot, sizeof(foot), "LauncherMount 0.90  ·  %s", v->free_space[0] ? v->free_space : "");
  set_color(r, t->line);
  SDL_RenderDrawLine(r, x + 32, UI_H - 66, x + w - 32, UI_H - 66);
  draw_text(r, f->tiny, foot, x + 32, UI_H - 52, t->text_dim, 0, 0);
  draw_text(r, f->tiny, "Arriba/Abajo elegir · X cambiar", x + w - 32, UI_H - 52, t->text_dim, 2, 0);
}

/* ---------- pantalla ---------- */

void ui_draw_loading(SDL_Renderer *r, const theme_t *t, const fonts_t *f, const char *msg) {
  set_color(r, t->bg);
  SDL_RenderClear(r);
  draw_text(r, f->small, "LAUNCHERMOUNT", UI_W / 2, UI_H / 2 - 50, t->accent, 1, 0);
  draw_text(r, f->title, msg, UI_W / 2, UI_H / 2 - 20, t->text, 1, 0);
}


/* =====================================================================
 * Diseño 1: Órbita (el original)
 * ===================================================================== */
static void draw_orbit(SDL_Renderer *r, const theme_t *t, const fonts_t *f, const view_t *v,
                       const anim_t *a, const game_t *shown) {
  planet_t planets[16];
  int n;
  draw_ellipse(r, ORBIT_CX, ORBIT_CY, ORBIT_RX, ORBIT_RY, t->line, 0);
  draw_ellipse(r, ORBIT_CX, ORBIT_CY + 10, ORBIT_RX - 120, ORBIT_RY - 60, t->line, 1);

  n = layout_orbit(t, v->count, a->scroll, planets);
  for (int i = 0; i < n; i++)
    if (planets[i].depth < 0.5f) draw_planet(r, t, v->items[planets[i].idx], &planets[i], 0);

  if (shown->category == CAT_GAME) {
    draw_disc(r, t, shown, a);
    draw_case(r, t, shown);
  } else {
    draw_tile(r, t, shown, a, TILE_CX, TILE_CY, TILE_D);
  }

  for (int i = 0; i < n; i++)
    if (planets[i].depth >= 0.5f)
      draw_planet(r, t, v->items[planets[i].idx], &planets[i], planets[i].idx == v->sel);

  draw_info(r, t, f, v->items[v->sel]);
}

/* Portada del juego como lámina sobre una placa de cristal (Editorial y
 * Constelación). Apps y Sistema usan el icono grande. */
static void draw_print(SDL_Renderer *r, const theme_t *t, const game_t *g, const anim_t *a,
                       int x, int y, int w, int h) {
  if (g->category != CAT_GAME) {
    int d = w < h ? w : h;
    draw_tile(r, t, g, a, x + w / 2, y + h / 2, d);
    return;
  }
  float e = ease_out(a->disc);
  SDL_Color white = { 255, 255, 255, 255 };
  int dy = (int)((1 - e) * 18);
  fill_rrect(r, x + 10, y + 20 + dy, w, h, 14, with_alpha(t->bg, (int)(150 * e)));
  glass(r, t, x, y + dy, w, h, 14);
  SDL_Rect art = { x + 14, y + 14 + dy, w - 28, h - 28 };
  SDL_Texture *tex = g->cover ? g->cover : library_art_of(g) ? library_art_of(g) : g->icon;
  if (tex) {
    SDL_SetTextureAlphaMod(tex, (Uint8)(255 * e));
    draw_cover(r, tex, art);
    SDL_SetTextureAlphaMod(tex, 255);
  }
  outline_rrect(r, art.x, art.y, art.w, art.h, 3, with_alpha(white, (int)(50 * e)));
}

/* Parte un texto en líneas de como mucho max_w píxeles (máx. 3). */
static int wrap_text(TTF_Font *font, const char *s, int max_w, char out[3][96]) {
  char word[96], line[96] = "";
  int n = 0;
  while (*s && n < 3) {
    int k = 0;
    while (*s == ' ') s++;
    while (*s && *s != ' ' && k < 95) word[k++] = *s++;
    word[k] = 0;
    if (!k) break;
    char test[200];
    snprintf(test, sizeof(test), "%s%s%s", line, line[0] ? " " : "", word);
    if (line[0] && text_w(font, test) > max_w) {
      snprintf(out[n++], 96, "%s", line);
      snprintf(line, sizeof(line), "%s", word);
    } else {
      snprintf(line, sizeof(line), "%.95s", test);
    }
  }
  if (line[0] && n < 3) snprintf(out[n++], 96, "%s", line);
  return n;
}

static const char *CAT_LABEL[] = { "JUEGO", "APLICACIÓN", "HOMEBREW", "SISTEMA" };

/* =====================================================================
 * Diseño 2: Editorial. Como la portada de una revista: número grande,
 * título con tipografía serif, datos en columnas y un índice a la derecha.
 * ===================================================================== */
static void draw_editorial(SDL_Renderer *r, const theme_t *t, const fonts_t *f, const view_t *v,
                           const anim_t *a, const game_t *shown) {
  float e = ease_out(a->disc);
  char buf[64], lines[3][96];
  int L = 56, slide = (int)((1 - e) * 36);

  for (int x = 0; x < 860; x += 2)                    /* sombra a la izquierda para leer el texto */
    fill_rrect(r, x, 0, 2, UI_H, 0, with_alpha(t->bg, (int)(170 * (1 - x / 860.0f))));

  /* número de la pieza y titular */
  g_text_alpha = (int)(255 * e);
  snprintf(buf, sizeof(buf), "%02d", v->sel + 1);
  int nw = draw_text(r, f->serif_big, buf, L - slide, 86, t->accent, 0, 0);
  int tx = L + nw + 28 - slide / 2;
  snprintf(buf, sizeof(buf), "%s  ·  %s", CAT_LABEL[shown->category],
           shown->category == CAT_GAME ? "PS5" : shown->category == CAT_SYSTEM ? "LAUNCHERMOUNT" : "PS5");
  draw_text(r, f->tiny, buf, tx, 124, t->text_dim, 0, 0);
  int nl = wrap_text(f->serif, shown->name, 760 - tx, lines);
  for (int i = 0; i < nl; i++) draw_text(r, f->serif, lines[i], tx, 142 + i * 58, t->text, 0, 790 - tx);

  /* filete y datos */
  int ry = 400;
  fill_rrect(r, L, ry, 700, 1, 0, with_alpha(t->text, 110));
  const char *labels[] = { "VERSIÓN", "ID", "ESTADO" };
  const char *values[] = { shown->version[0] ? shown->version : "—", shown->title_id,
                           shown->fav ? "Favorito" : "—" };
  for (int i = 0; i < 3; i++) {
    int cx = L + i * 236;
    draw_text(r, f->tiny, labels[i], cx, ry + 16, t->text_dim, 0, 0);
    draw_text(r, f->serif_mid, values[i], cx, ry + 34, i == 2 && shown->fav ? t->accent : t->text, 0, 220);
  }
  g_text_alpha = 255;

  /* columna derecha: lámina y luego el índice */
  int R = 884, RW = 348;
  draw_print(r, t, shown, a, R + 60, 96, 228, 290);
  draw_text(r, f->tiny, "ÍNDICE", R, 404, t->text_dim, 0, 0);
  snprintf(buf, sizeof(buf), "%d / %d", v->sel + 1, v->count);
  draw_text(r, f->tiny, buf, R + RW, 404, t->text_dim, 2, 0);
  fill_rrect(r, R, 422, RW, 1, 0, with_alpha(t->text, 110));
  int first = v->sel - 2;
  if (first > v->count - 5) first = v->count - 5;
  if (first < 0) first = 0;
  for (int i = 0; i < 5 && first + i < v->count; i++) {
    int idx = first + i, y = 428 + i * 29, sel = idx == v->sel;
    const game_t *it = v->items[idx];
    if (sel) fill_rrect(r, R - 10, y, 3, 22, 1, t->accent);
    snprintf(buf, sizeof(buf), "%02d", idx + 1);
    draw_text(r, f->tiny, buf, R, y + 4, sel ? t->accent : t->text_dim, 0, 0);
    draw_text(r, sel ? f->body : f->small, it->name, R + 30, y + (sel ? 1 : 3),
              sel ? t->accent : t->text, 0, RW - 60);
    if (it->fav) draw_text(r, f->tiny, "★", R + RW, y + 4, t->accent, 2, 0);
    fill_rrect(r, R, y + 27, RW, 1, 0, with_alpha(t->text, 40));
  }
}

/* =====================================================================
 * Diseño 3: Constelación. La biblioteca como un mapa de estrellas: grupos
 * de seis unidos por líneas; la cámara viaja hasta la estrella elegida.
 * ===================================================================== */
#define CL_SIZE 6
static const float CL_PTS[CL_SIZE][2] = {
  { -150, -10 }, { -70, -95 }, { 15, -30 }, { 105, -110 }, { 150, 25 }, { 40, 85 } };

static void star_pos(int i, float *x, float *y) {
  int c = i / CL_SIZE, k = i % CL_SIZE;
  float flip = (c & 1) ? -1.0f : 1.0f;
  *x = 420 + c * 470 + CL_PTS[k][0];
  *y = (c & 1 ? 420 : 330) + CL_PTS[k][1] * flip;
}

static void draw_constellation(SDL_Renderer *r, const theme_t *t, const fonts_t *f,
                               const view_t *v, const anim_t *a, const game_t *shown) {
  float e = ease_out(a->disc);
  SDL_Color white = { 255, 255, 255, 255 };
  char buf[96];

  fill_rrect(r, 0, 0, UI_W, UI_H, 0, with_alpha(t->bg, 110));      /* cielo más oscuro */

  /* cámara: sigue a la posición animada de la órbita (a->scroll) */
  float s = a->scroll;
  while (s < 0) s += v->count;
  while (s >= v->count) s -= v->count;
  int i0 = (int)s, i1 = (i0 + 1) % v->count;
  float fr = s - i0, x0, y0, x1, y1;
  star_pos(i0, &x0, &y0);
  star_pos(i1, &x1, &y1);
  if (i1 == 0) { x1 = x0; y1 = y0; }
  float camx = x0 + (x1 - x0) * fr - 470, camy = (y0 + (y1 - y0) * fr) - 380;
  camy *= 0.5f;

  /* fondo de estrellas fijas, con paralaje */
  unsigned seed = 12345;
  for (int i = 0; i < 170; i++) {
    seed = seed * 1103515245u + 12345u; int sx = (seed >> 8) % 2600;
    seed = seed * 1103515245u + 12345u; int sy = (seed >> 8) % UI_H;
    seed = seed * 1103515245u + 12345u; int b = 40 + (seed >> 8) % 120;
    int px = ((sx - (int)(camx * 0.25f)) % 1300 + 1300) % 1300 - 10;
    SDL_SetRenderDrawColor(r, 220, 230, 255, b);
    SDL_RenderDrawPoint(r, px, sy);
    if (b > 140) SDL_RenderDrawPoint(r, px + 1, sy);
  }

  /* líneas entre estrellas */
  for (int i = 0; i + 1 < v->count; i++) {
    float ax, ay, bx, by;
    star_pos(i, &ax, &ay); star_pos(i + 1, &bx, &by);
    ax -= camx; bx -= camx; ay -= camy; by -= camy;
    if ((ax < -200 && bx < -200) || (ax > UI_W + 200 && bx > UI_W + 200)) continue;
    int same = i / CL_SIZE == (i + 1) / CL_SIZE;
    SDL_Color c = with_alpha(mix(t->line, t->text, 0.35f), same ? 120 : 50);
    set_color(r, c);
    SDL_RenderDrawLine(r, (int)ax, (int)ay, (int)bx, (int)by);
  }

  /* nombre de cada grupo: primeras letras de su primer y último título */
  for (int c = 0; c * CL_SIZE < v->count; c++) {
    float cx = 420 + c * 470 - camx, cy = (c & 1 ? 420 : 330) - camy;
    if (cx < -300 || cx > UI_W + 300) continue;
    int last = c * CL_SIZE + CL_SIZE - 1;
    if (last >= v->count) last = v->count - 1;
    const char *n0 = v->items[c * CL_SIZE]->name, *n1 = v->items[last]->name;
    snprintf(buf, sizeof(buf), "%c  —  %c", n0[0] ? n0[0] : '?', n1[0] ? n1[0] : '?');
    int up = (c & 1) ? 140 : -175;
    draw_text(r, f->small, buf, (int)cx, (int)(cy + up), t->text_dim, 1, 0);
  }

  /* estrellas */
  for (int i = 0; i < v->count; i++) {
    float x, y;
    star_pos(i, &x, &y);
    x -= camx; y -= camy;
    if (x < -80 || x > UI_W + 80 || i == v->sel) continue;
    const game_t *g = v->items[i];
    float d = g->fav ? 52 : 40;
    for (int k = 3; k >= 1; k--)                                 /* resplandor */
      fill_circle(r, x, y, d / 2 + k * 7, with_alpha(g->fav ? t->accent : white, 10));
    if (g->round) {
      SDL_Rect dst = { (int)(x - d / 2), (int)(y - d / 2), (int)d, (int)d };
      SDL_SetTextureAlphaMod(g->round, 190);
      SDL_RenderCopy(r, g->round, NULL, &dst);
      SDL_SetTextureAlphaMod(g->round, 255);
    } else {
      fill_circle(r, x, y, d / 2, with_alpha(white, 160));
    }
  }

  /* estrella seleccionada: grande, con anillo y halo */
  {
    float x, y;
    star_pos(v->sel, &x, &y);
    x -= camx; y -= camy;
    const game_t *g = v->items[v->sel];
    float d = 96 + 8 * e;
    for (int k = 6; k >= 1; k--) fill_circle(r, x, y, d / 2 + k * 9, with_alpha(t->accent, 9));
    fill_circle(r, x, y, d / 2 + 7, with_alpha(t->bg, 230));
    ring(r, x, y, d / 2 + 5, t->accent);
    ring(r, x, y, d / 2 + 4, t->accent);
    if (g->round) {
      SDL_Rect dst = { (int)(x - d / 2), (int)(y - d / 2), (int)d, (int)d };
      SDL_RenderCopy(r, g->round, NULL, &dst);
    }

    /* ficha de cristal a la derecha de la estrella */
    int cw = 400, ch = 196;
    int cx = (int)(x + d / 2 + 40), cy = (int)(y - ch / 2) + (int)((1 - e) * 16);
    if (cy < 96) cy = 96;
    if (cy + ch > 560) cy = 560 - ch;
    if (cx + cw > UI_W - 40) cx = UI_W - 40 - cw;
    stroke(r, x + d / 2 + 8, y, cx, cy + ch / 2, 1.5f, with_alpha(t->accent, (int)(160 * e)));
    glass(r, t, cx, cy, cw, ch, 18);
    draw_print(r, t, shown, a, cx + 14, cy + 14, 128, ch - 28);
    int tx = cx + 158, tw = cw - 172;
    g_text_alpha = (int)(255 * e);
    draw_text(r, f->tiny, CAT_LABEL[shown->category], tx, cy + 20, t->accent, 0, 0);
    if (shown->logo) {
      SDL_Rect box = { tx, cy + 40, tw, 58 };
      SDL_SetTextureAlphaMod(shown->logo, g_text_alpha);
      draw_fit(r, shown->logo, box);
      SDL_SetTextureAlphaMod(shown->logo, 255);
    } else {
      char lines[3][96];
      int nl = wrap_text(f->title, shown->name, tw, lines);
      for (int i = 0; i < nl && i < 2; i++) draw_text(r, f->title, lines[i], tx, cy + 38 + i * 36, t->text, 0, tw);
    }
    snprintf(buf, sizeof(buf), "%s%s%s", shown->title_id, shown->version[0] ? "  ·  v" : "",
             shown->version);
    draw_text(r, f->small, buf, tx, cy + 120, t->text_dim, 0, tw);
    if (shown->fav) draw_text(r, f->small, "★ Favorito", tx, cy + 146, t->accent, 0, 0);
    g_text_alpha = 255;
  }
}

/* =====================================================================
 * Diseño 4: Sistema solar. El elegido es el sol; el resto de la pestaña son
 * planetas, cada uno en su órbita (los más cercanos son los siguientes).
 * ===================================================================== */
#define SUN_X 330
#define SUN_Y 380
#define SOLAR_RINGS 7

static void solar_planet(int k, float *x, float *y, float *depth) {
  float rx = 130 + k * 62, ry = rx * 0.42f;
  float ang = -0.9f + k * 0.95f + SDL_GetTicks() / 1000.0f * (0.22f / (k + 1));
  *x = SUN_X + cosf(ang) * rx;
  *y = SUN_Y + sinf(ang) * ry;
  *depth = sinf(ang);                       /* < 0: por detrás del sol */
}

static void draw_round_tex(SDL_Renderer *r, SDL_Texture *tex, float cx, float cy, float d, int alpha) {
  if (!tex) return;
  SDL_Rect dst = { (int)(cx - d / 2), (int)(cy - d / 2), (int)d, (int)d };
  SDL_SetTextureAlphaMod(tex, alpha);
  SDL_RenderCopy(r, tex, NULL, &dst);
  SDL_SetTextureAlphaMod(tex, 255);
}

static void draw_solar(SDL_Renderer *r, const theme_t *t, const fonts_t *f, const view_t *v,
                       const anim_t *a, const game_t *shown) {
  float e = ease_out(a->disc);
  SDL_Color white = { 255, 255, 255, 255 };
  int n = v->count - 1 < SOLAR_RINGS ? v->count - 1 : SOLAR_RINGS;
  char buf[96];

  fill_rrect(r, 0, 0, UI_W, UI_H, 0, with_alpha(t->bg, 90));
  for (int k = 9; k >= 1; k--)                               /* luz del sol en el espacio */
    fill_circle(r, SUN_X, SUN_Y, 90 + k * 34, with_alpha(t->accent, 5));
  for (int k = 0; k < SOLAR_RINGS; k++) {
    float rx = 130 + k * 62;
    draw_ellipse(r, SUN_X, SUN_Y, (int)rx, (int)(rx * 0.42f), with_alpha(t->text, 46 - k * 4), 0);
  }

  float px[SOLAR_RINGS], py[SOLAR_RINGS], pd[SOLAR_RINGS];
  for (int k = 0; k < n; k++) solar_planet(k, &px[k], &py[k], &pd[k]);

  for (int pass = 0; pass < 2; pass++) {
    if (pass == 1) {                                       /* el sol, entre las dos mitades */
      float sx = SUN_X, sy = SUN_Y;
      if (!a->closing && e < 1 && n > 0) {                 /* llega desde la primera órbita */
        sx = px[0] + (SUN_X - px[0]) * e;
        sy = py[0] + (SUN_Y - py[0]) * e;
      }
      float d = 150 * (0.55f + 0.45f * e);
      for (int k = 6; k >= 1; k--) fill_circle(r, sx, sy, d / 2 + k * 10, with_alpha(t->accent, 14));
      ring(r, sx, sy, d / 2 + 4, t->accent);
      ring(r, sx, sy, d / 2 + 3, t->accent);
      ring(r, sx, sy, d / 2 + 2, with_alpha(t->accent, 160));
      draw_round_tex(r, shown->round ? shown->round : shown->icon, sx, sy, d, 255);
    }
    for (int k = 0; k < n; k++) {
      if ((pd[k] < 0) != (pass == 0)) continue;
      const game_t *g = v->items[(v->sel + 1 + k) % v->count];
      float d = (46 - k * 3.5f) * (0.85f + 0.15f * pd[k]);
      fill_circle(r, px[k], py[k], d / 2 + 6, with_alpha(white, 14));
      draw_round_tex(r, g->round ? g->round : g->icon, px[k], py[k], d, pd[k] < 0 ? 170 : 235);
      if (k == 0) draw_text(r, f->tiny, "siguiente", (int)px[k], (int)(py[k] + d / 2 + 6), t->text_dim, 1, 0);
    }
  }

  /* ficha del sol */
  int cx = 820, cy = 110, cw = 412, ch = 214;
  glass(r, t, cx, cy, cw, ch, 22);
  draw_print(r, t, shown, a, cx + 18, cy + 18, 140, ch - 36);
  int tx = cx + 176, tw = cw - 194;
  g_text_alpha = (int)(255 * e);
  snprintf(buf, sizeof(buf), "%s", CAT_LABEL[shown->category]);
  draw_text(r, f->tiny, buf, tx, cy + 24, t->accent, 0, 0);
  if (shown->logo) {
    SDL_Rect box = { tx, cy + 44, tw, 64 };
    SDL_SetTextureAlphaMod(shown->logo, g_text_alpha);
    draw_fit(r, shown->logo, box);
    SDL_SetTextureAlphaMod(shown->logo, 255);
  } else {
    char lines[3][96];
    int nl = wrap_text(f->title, shown->name, tw, lines);
    for (int i = 0; i < nl && i < 2; i++) draw_text(r, f->title, lines[i], tx, cy + 42 + i * 36, t->text, 0, tw);
  }
  snprintf(buf, sizeof(buf), "%s%s%s", shown->title_id, shown->version[0] ? "  ·  v" : "", shown->version);
  draw_text(r, f->small, buf, tx, cy + 128, t->text_dim, 0, tw);
  if (shown->fav) draw_text(r, f->small, "★ Favorito", tx, cy + 154, t->accent, 0, 0);
  g_text_alpha = 255;

  /* próximos planetas */
  int ly = cy + ch + 16, rows = n < 5 ? n : 5;
  if (rows > 0) {
    glass(r, t, cx, ly, cw, 44 + rows * 28, 18);
    draw_text(r, f->tiny, "EN ÓRBITA", cx + 22, ly + 16, t->text_dim, 0, 0);
    for (int k = 0; k < rows; k++) {
      const game_t *g = v->items[(v->sel + 1 + k) % v->count];
      draw_round_tex(r, g->round ? g->round : g->icon, cx + 32, ly + 50 + k * 28, 20, 255);
      draw_text(r, f->small, g->name, cx + 52, ly + 41 + k * 28, t->text, 0, cw - 90);
      if (g->fav) draw_text(r, f->tiny, "★", cx + cw - 22, ly + 43 + k * 28, t->accent, 2, 0);
    }
  }
}

/* Breve información del juego: /data/launchermount/info/<ID>.txt (0.72) */
static const char *game_info(const game_t *g) {
  static char id[16], txt[600];
  if (strcmp(id, g->title_id)) {
    char p[96];
    FILE *fp;
    snprintf(id, sizeof(id), "%s", g->title_id);
    txt[0] = 0;
    snprintf(p, sizeof(p), "/data/launchermount/info/%s.txt", g->title_id);
    if ((fp = fopen(p, "r"))) {
      size_t n = fread(txt, 1, sizeof(txt) - 1, fp);
      txt[n] = 0;
      fclose(fp);
      for (char *c = txt; *c; c++) if (*c == '\n' || *c == '\r' || *c == '\t') *c = ' ';
    }
  }
  return txt[0] ? txt : NULL;
}

/* Parte un texto largo en hasta n líneas de max_w píxeles; la última acaba en «…» si no cabe */
static int wrap_long(TTF_Font *font, const char *s, int max_w, char out[][160], int n) {
  int k = 0;
  char line[160] = "";
  while (*s && k < n) {
    char word[96]; int w = 0;
    while (*s == ' ') s++;
    while (*s && *s != ' ' && w < 95) word[w++] = *s++;
    word[w] = 0;
    if (!w) break;
    char test[256];
    snprintf(test, sizeof(test), "%s%s%s", line, line[0] ? " " : "", word);
    if (line[0] && text_w(font, test) > max_w) {
      if (k == n - 1) { snprintf(out[k++], 160, "%.150s…", line); return k; }
      snprintf(out[k++], 160, "%s", line);
      snprintf(line, sizeof(line), "%s", word);
    } else snprintf(line, sizeof(line), "%.159s", test);
  }
  if (line[0] && k < n) snprintf(out[k++], 160, "%s", line);
  return k;
}

/* =====================================================================
 * Diseño 6: Rueda (estilo HyperSpin/Batocera). El arte del juego es el fondo;
 * a la izquierda una ventana con los datos y la información; a la derecha la
 * rueda curva con los títulos (o logos). ↑↓ gira.
 * ===================================================================== */
static void draw_wheel(SDL_Renderer *r, const theme_t *t, const fonts_t *f, const view_t *v,
                       const anim_t *a, const game_t *shown) {
  float e = ease_out(a->disc);
  SDL_Color white = { 255, 255, 255, 255 };
  char buf[128], lines[5][160];
  int L = 56, slide = (int)((1 - e) * 20);

  for (int x = 0; x < 760; x += 2)                     /* sombra suave a la izquierda */
    fill_rrect(r, x, 0, 2, UI_H, 0, with_alpha(t->bg, (int)(150 * (1 - x / 760.0f))));

  /* logo o título */
  g_text_alpha = (int)(255 * e);
  if (shown->logo) {
    SDL_Rect lb = { L - slide, 200, 520, 110 };
    SDL_SetTextureAlphaMod(shown->logo, g_text_alpha);
    draw_fit(r, shown->logo, lb);
    SDL_SetTextureAlphaMod(shown->logo, 255);
  } else {
    int nl = wrap_text(f->hero, shown->name, 620, (char (*)[96])lines);
    for (int i = 0; i < nl && i < 2; i++) draw_text(r, f->hero, ((char (*)[96])lines)[i], L - slide, 236 + i * 56 - (nl > 1 ? 56 : 0), t->text, 0, 640);
  }

  /* la ventana con los datos */
  const char *info = game_info(shown);
  int nl = info ? wrap_long(f->small, info, 560, lines, 4) : 0;
  int wy = 326, wh = 96 + nl * 26 + (info ? 26 : 0);
  glass(r, t, L - 16, wy, 620, wh, 18);
  snprintf(buf, sizeof(buf), "%s  ·  %s", CAT_LABEL[shown->category],
           shown->category == CAT_GAME ? "PS5" : "PS5");
  draw_text(r, f->tiny, buf, L + 4, wy + 18, t->accent, 0, 0);
  snprintf(buf, sizeof(buf), "%s%s%s%s", shown->title_id, shown->version[0] ? "  ·  v" : "", shown->version,
           shown->fav ? "  ·  ★ Favorito" : "");
  draw_text(r, f->body, buf, L + 4, wy + 40, t->text, 0, 580);
  for (int i = 0; i < nl; i++) draw_text(r, f->small, lines[i], L + 4, wy + 84 + i * 26, t->text_dim, 0, 580);
  if (info) draw_text(r, f->tiny, "Fuente: Wikipedia", L + 4, wy + 84 + nl * 26 + 6, with_alpha(t->text_dim, 160), 0, 0);
  g_text_alpha = 255;

  /* rueda: los de lejos primero, el elegido encima y saliendo hacia delante */
  const float R = 470, cx = UI_W + 210, cy = UI_H / 2 + 10, step = 0.30f;
  int base = (int)floorf(a->scroll + 0.5f);
  for (int ring_k = 5; ring_k >= 0; ring_k--) {
    for (int sgn = -1; sgn <= 1; sgn += 2) {
      if (ring_k == 0 && sgn == 1) continue;
      int idx = base + ring_k * sgn;
      if (idx < 0 || idx >= v->count) continue;
      float off = idx - a->scroll, ang = off * step;
      float d = fabsf(off), near = d < 1 ? 1 - d : 0;
      float x = cx - R * cosf(ang) - 90 * near, y = cy + R * sinf(ang) * 0.95f;
      float sc = 1.0f - (d > 3.5f ? 3.5f : d) * 0.13f;
      int sel = idx == v->sel;
      int w = (int)(380 * sc), h = (int)(84 * sc);
      int px = (int)x - w / 2, py = (int)y - h / 2;
      if (py < -h || py > UI_H) continue;
      const game_t *it = v->items[idx];
      int alpha = 255 - (int)((d > 4 ? 4 : d) * 45);
      fill_rrect(r, px + 6, py + 10, w, h, h / 2, with_alpha(t->bg, alpha / 2));
      fill_rrect(r, px, py, w, h, h / 2, with_alpha(sel ? mixc(t->bg, t->accent, 36) : t->bg, sel ? 240 : alpha * 3 / 4));
      outline_rrect(r, px, py, w, h, h / 2, with_alpha(sel ? t->accent : white, sel ? 255 : alpha / 4));
      if (sel) {
        outline_rrect(r, px + 1, py + 1, w - 2, h - 2, h / 2 - 1, t->accent);
        outline_rrect(r, px + 2, py + 2, w - 4, h - 4, h / 2 - 2, with_alpha(t->accent, 140));
      }
      if (it->logo) {
        SDL_Rect lb = { px + h / 2, py + h / 8, w - h, h - h / 4 };
        SDL_SetTextureAlphaMod(it->logo, (Uint8)alpha);
        draw_fit(r, it->logo, lb);
        SDL_SetTextureAlphaMod(it->logo, 255);
      } else {
        g_text_alpha = alpha;
        TTF_Font *ft = sc > 0.9f ? f->title : sc > 0.7f ? f->body : f->small;
        int th = TTF_FontHeight(ft);
        draw_text(r, ft, it->name, px + w / 2, py + (h - th) / 2, sel ? t->accent : t->text, 1, w - h);
        g_text_alpha = 255;
      }
    }
  }
}

/* =====================================================================
 * Diseño 7: Revelado. Las carátulas son fotos colgadas con pinzas de una
 * cuerda, en un cuarto oscuro; solo la del centro tiene luz, el resto se ven
 * a contraluz. Fotos de distintos formatos y tamaños. ← → corre las fotos.
 * ===================================================================== */
static const int PH_FMT[4][2] = { { 156, 196 }, { 214, 158 }, { 172, 172 }, { 140, 186 } };
static void photo_size(const game_t *g, int idx, int *w, int *h) {
  int k = (idx * 7 + g->title_id[6] + g->title_id[7]) & 3;
  float s = 0.92f + ((idx * 13 + g->title_id[8]) % 5) * 0.04f;   /* 0,92 .. 1,08 */
  *w = (int)(PH_FMT[k][0] * s); *h = (int)(PH_FMT[k][1] * s);
}
#define PH_SCALE 2              /* las fotos se hacen al doble, para que la central se vea nítida */
#define PIN_H 40                /* alto de la pinza (sobresale por arriba), a escala 1 */
static struct { const game_t *g; int w, h; SDL_Texture *lit, *dark; Uint32 used; } g_photo[16];

static void draw_pin(SDL_Renderer *r, int cx, int top, int S) {   /* pinza de madera con muelle */
  SDL_Color wood = { 0xC2, 0x93, 0x5E, 255 }, wood2 = { 0xA4, 0x76, 0x46, 255 }, grain = { 0x8A, 0x60, 0x38, 255 };
  int hw = 7 * S, ph = PIN_H * S;
  fill_rrect(r, cx - hw - S, top, hw, ph, 2 * S, wood);          /* mitad izquierda */
  fill_rrect(r, cx + S, top, hw, ph, 2 * S, wood2);              /* mitad derecha */
  for (int k = 0; k < 3; k++)                                    /* vetas */
    fill_rrect(r, cx - hw + k * 2 * S, top + 4 * S, S, ph - 8 * S, 0, with_alpha(grain, 90));
  fill_rrect(r, cx - 1 * S, top + 2 * S, 2 * S, ph - 4 * S, 0, (SDL_Color){ 0x6A, 0x48, 0x28, 255 });   /* junta */
  int sy = top + ph * 38 / 100;                                  /* muelle de metal */
  fill_rrect(r, cx - hw - 2 * S, sy, 2 * hw + 4 * S, 5 * S, 2 * S, (SDL_Color){ 0xC8, 0xCC, 0xD3, 255 });
  fill_rrect(r, cx - hw - 2 * S, sy, 2 * hw + 4 * S, 2 * S, S, (SDL_Color){ 0xEE, 0xF0, 0xF3, 255 });
  for (int k = -1; k <= 1; k++)
    fill_rrect(r, cx + k * 3 * S - S, sy - 1 * S, 2 * S, 7 * S, S, (SDL_Color){ 0x8D, 0x92, 0x9B, 255 });
}

/* 0.75: la foto se pinta en una textura destino, se leen sus píxeles y de ahí
 * salen dos texturas estáticas: la iluminada (tono cálido y luz que cae hacia
 * abajo) y la silueta (casi negra, con un filo tenue que deja intuir el contorno). */
static int photo_get(SDL_Renderer *r, const game_t *g, int w, int h, SDL_Texture **lit, SDL_Texture **dark) {
  int victim = 0;
  *lit = *dark = NULL;
  for (int i = 0; i < 16; i++) {
    if (g_photo[i].g == g && g_photo[i].w == w && g_photo[i].lit) {
      g_photo[i].used = SDL_GetTicks(); *lit = g_photo[i].lit; *dark = g_photo[i].dark; return 0;
    }
    if (g_photo[i].used < g_photo[victim].used) victim = i;
  }
  if (g_photo[victim].lit) SDL_DestroyTexture(g_photo[victim].lit);
  if (g_photo[victim].dark) SDL_DestroyTexture(g_photo[victim].dark);
  g_photo[victim].lit = g_photo[victim].dark = NULL;
  g_photo[victim].g = g; g_photo[victim].w = w; g_photo[victim].h = h; g_photo[victim].used = SDL_GetTicks();
  int S = PH_SCALE, TW = w * S, TH = (h + PIN_H / 2) * S, top = PIN_H / 2 * S;
  SDL_Texture *pt = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, TW, TH);
  Uint32 *px = malloc((size_t)TW * TH * 4), *dk = malloc((size_t)TW * TH * 4);
  if (!pt || !px || !dk) { if (pt) SDL_DestroyTexture(pt); free(px); free(dk); return -1; }
  SDL_Texture *old = SDL_GetRenderTarget(r);
  SDL_SetRenderTarget(r, pt);
  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawColor(r, 0, 0, 0, 0);
  SDL_RenderClear(r);
  int bw = 9 * S, bb = 22 * S;                                   /* borde blanco; abajo más ancho */
  fill_rrect(r, 0, top, TW, TH - top, 2 * S, (SDL_Color){ 0xF4, 0xF1, 0xE8, 255 });
  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
  SDL_Rect in = { bw, top + bw, TW - 2 * bw, TH - top - bw - bb };
  SDL_Texture *img = g->cover ? g->cover : g->icon;
  if (img) draw_cover(r, img, in);
  else fill_rrect(r, in.x, in.y, in.w, in.h, 0, (SDL_Color){ 40, 40, 44, 255 });
  outline_rrect(r, in.x, in.y, in.w, in.h, 0, (SDL_Color){ 0, 0, 0, 40 });
  draw_pin(r, TW / 2, 0, S);
  SDL_Rect all = { 0, 0, TW, TH };
  int ok = SDL_RenderReadPixels(r, &all, SDL_PIXELFORMAT_ARGB8888, px, TW * 4) == 0;
  SDL_SetRenderTarget(r, old);
  SDL_DestroyTexture(pt);
  if (!ok) { free(px); free(dk); return -1; }
  for (int y = 0; y < TH; y++) {
    float fall = 1.10f - 0.52f * (float)(y - top) / (TH - top);  /* 0.85: clara arriba, más oscura abajo */
    if (fall > 1.10f) fall = 1.10f;
    for (int x = 0; x < TW; x++) {
      Uint32 c = px[y * TW + x];
      Uint32 al = c >> 24;
      int R = (int)(((c >> 16) & 255) * fall), G = (int)(((c >> 8) & 255) * fall * 0.94f),
          B = (int)((c & 255) * fall * 0.82f);
      if (R > 255) R = 255; if (G > 255) G = 255; if (B > 255) B = 255;
      px[y * TW + x] = (al << 24) | (R << 16) | (G << 8) | B;
      /* silueta: opaca y casi negra; filo de 1-2 px algo más claro en el borde */
      Uint32 edge = 0;
      if (al > 128) {
        int e = 2 * S;
        for (int k = 1; k <= e && !edge; k++) {
          if (x - k < 0 || x + k >= TW || y - k < 0 || y + k >= TH) edge = k;
          else if ((px[y * TW + x - k] >> 24) < 128 || (px[y * TW + x + k] >> 24) < 128 ||
                   (px[(y - k) * TW + x] >> 24) < 128) edge = k;
        }
      }
      if (al <= 128) dk[y * TW + x] = 0;
      else if (edge) { int v = 26 - edge * 4; dk[y * TW + x] = 0xFF000000u | (v + 8) << 16 | (v + 3) << 8 | (v - 2); }
      else dk[y * TW + x] = 0xFF070605u;
    }
  }
  SDL_Texture *tl = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, TW, TH);
  SDL_Texture *td = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, TW, TH);
  if (tl) { SDL_UpdateTexture(tl, NULL, px, TW * 4); SDL_SetTextureBlendMode(tl, SDL_BLENDMODE_BLEND); }
  if (td) { SDL_UpdateTexture(td, NULL, dk, TW * 4); SDL_SetTextureBlendMode(td, SDL_BLENDMODE_BLEND); }
  free(px); free(dk);
  g_photo[victim].lit = tl; g_photo[victim].dark = td;
  *lit = tl; *dark = td;
  return 0;
}

static float rope_y(float x) {                       /* la cuerda cuelga en curva */
  float u = (x - UI_W / 2.0f) / (UI_W / 2.0f);
  return 118 + 52 * (1 - u * u) - x * 0.015f;
}

/* Fondo del cuarto oscuro, calculado una vez píxel a píxel (sin escalones):
 * haz de la lámpara, charco de luz, polvo, la pantalla metálica y la bombilla
 * con su halo, viñeta y grano. */
static SDL_Texture *g_dr_bg;
#define DR_LAMP_Y 46
static void darkroom_bg(SDL_Renderer *r) {
  if (g_dr_bg) return;
  Uint32 *px = malloc((size_t)UI_W * UI_H * 4);
  if (!px) return;
  const float cx = UI_W / 2.0f, ly = -40, tanc = 0.75f;
  Uint32 seed = 12345;
  for (int y = 0; y < UI_H; y++) {
    for (int x = 0; x < UI_W; x++) {
      float dx = x - cx, dy = y - ly;
      float c = 1 - fabsf(dx) / (dy * tanc); if (c < 0) c = 0;
      c = c * c * sqrtf(c);
      float dd = (dx * dx + dy * dy) / (700.0f * 700.0f);
      c /= 1 + 3 * dd;
      float px_ = dx / 210.0f, py_ = (y - 420) / 200.0f;
      float pool = expf(-(px_ * px_ + py_ * py_));
      float L = 0.055f * c + 0.075f * pool;
      seed = seed * 1664525u + 1013904223u;
      float rnd = (seed >> 8) / 16777216.0f;
      if (rnd > 0.9993f) L += c * 0.6f * (rnd - 0.9993f) / 0.0007f;     /* motas de polvo */
      float wh = y < 40 ? 1 : y > 230 ? 0 : 1 - (y - 40) / 190.0f;     /* 0.82: luz blanca arriba */
      float R = L, G = L * (0.80f + 0.20f * wh), B = L * (0.55f + 0.45f * wh);
      /* 0.81: sin lámpara ni bombilla; la luz entra desde arriba, fuera de la pantalla */
      float vx = dx / UI_W, vy = (y - UI_H / 2.0f) / UI_H;
      float vig = 1 - 0.7f * (vx * vx + vy * vy);
      seed = seed * 1664525u + 1013904223u;
      float grain = ((seed >> 8) / 16777216.0f - 0.5f) * 0.004f;
      R = R * vig + grain; G = G * vig + grain; B = B * vig + grain;
      R = 1 - expf(-R * 1.6f); G = 1 - expf(-G * 1.6f); B = 1 - expf(-B * 1.6f);
      int ir = (int)(R * 255 + 0.5f), ig = (int)(G * 255 + 0.5f), ib = (int)(B * 255 + 0.5f);
      ir = ir < 0 ? 0 : ir > 255 ? 255 : ir; ig = ig < 0 ? 0 : ig > 255 ? 255 : ig; ib = ib < 0 ? 0 : ib > 255 ? 255 : ib;
      px[y * UI_W + x] = 0xFF000000u | ir << 16 | ig << 8 | ib;
    }
  }
  g_dr_bg = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, UI_W, UI_H);
  if (g_dr_bg) { SDL_UpdateTexture(g_dr_bg, NULL, px, UI_W * 4); SDL_SetTextureBlendMode(g_dr_bg, SDL_BLENDMODE_NONE); }
  free(px);
}

/* 0.78: el haz intenso de la bombilla va POR DELANTE de la cuerda y las fotos:
 * textura aparte que se suma (blend ADD) al final. */
static SDL_Texture *g_dr_beam;
#define BEAM_W 900
#define BEAM_H 300
static void darkroom_beam(SDL_Renderer *r) {
  if (g_dr_beam) return;
  Uint32 *px = malloc((size_t)BEAM_W * BEAM_H * 4);
  if (!px) return;
  for (int j = 0; j < BEAM_H; j++) {
    int y = j;                                       /* 0.81: el haz entra por el borde de arriba */
    float yb = (float)(y + 70), half = 70 + yb * 0.95f;   /* cono normal, abierto (0.83) */
    float fade = y < 170 ? 1 : y > 300 ? 0 : 1 - (y - 170) / 130.0f;
    for (int i = 0; i < BEAM_W; i++) {
      float dx = i - BEAM_W / 2.0f, tt = fabsf(dx) / half, v = 0;
      if (tt < 1) { float p = (1 - tt * tt) * (1 - tt * tt); v = 0.58f * expf(-y / 230.0f) * p * fade * fade;   /* 0.85: más brillante */ }
      float wh = y < 110 ? 1 : y > 290 ? 0 : 1 - (y - 110) / 180.0f;   /* 0.85: blanco hasta más abajo */
      int R = (int)(v * 255), G = (int)(v * 255 * (0.86f + 0.14f * wh)), B = (int)(v * 255 * (0.62f + 0.38f * wh));
      px[j * BEAM_W + i] = 0xFF000000u | R << 16 | G << 8 | B;
    }
  }
  g_dr_beam = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, BEAM_W, BEAM_H);
  if (g_dr_beam) { SDL_UpdateTexture(g_dr_beam, NULL, px, BEAM_W * 4); SDL_SetTextureBlendMode(g_dr_beam, SDL_BLENDMODE_ADD); }
  free(px);
}

static void draw_darkroom(SDL_Renderer *r, const theme_t *t, const fonts_t *f, const view_t *v,
                          const anim_t *a, const game_t *shown) {
  SDL_Color warm = { 0xEB, 0xE1, 0xCD, 255 };
  char buf[96];
  const int CX = UI_W / 2;
  darkroom_bg(r);
  if (g_dr_bg) SDL_RenderCopy(r, g_dr_bg, NULL, NULL);
  else { SDL_SetRenderDrawColor(r, 0, 0, 0, 255); SDL_RenderClear(r); }
  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);

  /* cuerda: en penumbra, iluminada bajo la lámpara */
  for (int x = 0; x < UI_W; x += 4) {
    float u = (x - CX) / 230.0f, b = 0.08f + 0.62f * expf(-u * u);
    SDL_SetRenderDrawColor(r, (Uint8)(0xC0 * b), (Uint8)(0xAD * b), (Uint8)(0x8C * b), 255);
    for (int k = 0; k < 2; k++) SDL_RenderDrawLine(r, x, (int)rope_y(x) + k, x + 4, (int)rope_y(x + 4) + k);
  }

  const float gap = 200;
  int base = (int)floorf(a->scroll + 0.5f);
  for (int pass = 0; pass < 2; pass++) {
    for (int k = -4; k <= 4; k++) {
      int idx = base + k;
      if (idx < 0 || idx >= v->count) continue;
      float off = idx - a->scroll;
      int center = fabsf(off) < 0.5f;
      if ((pass == 1) != center) continue;
      float x = CX + off * gap;
      const game_t *it = v->items[idx];
      int pw, ph;
      photo_size(it, idx, &pw, &ph);
      if (x < -pw || x > UI_W + pw) continue;
      SDL_Texture *lit, *dark;
      photo_get(r, it, pw, ph, &lit, &dark);
      if (!lit || !dark) continue;
      float d = fabsf(off); if (d > 1) d = 1;
      float tilt = (float)((int)((idx * 37 + it->title_id[5] * 11) % 17) - 8) * d;
      float sc = 1.0f + 0.36f * (1 - d);
      int w = (int)(pw * sc), h = (int)((ph + PIN_H / 2) * sc);
      SDL_Rect dst = { (int)x - w / 2, (int)rope_y(x) - (int)(PIN_H * 0.4f * sc), w, h };
      SDL_Point pin = { w / 2, (int)(PIN_H * 0.4f * sc) };
      if (d < 1) {                                     /* sombra suave en la pared */
        for (int s = 0; s < 3; s++) {
          SDL_Rect sh = { dst.x - 2 + s * 2, dst.y + 12 + s * 5, dst.w, dst.h };   /* luz delante y arriba: sombra hacia abajo */
          SDL_SetTextureAlphaMod(dark, (Uint8)(85 * (1 - d)));
          SDL_RenderCopyEx(r, dark, NULL, &sh, tilt, &pin, SDL_FLIP_NONE);
        }
      }
      SDL_SetTextureAlphaMod(dark, 255);
      SDL_RenderCopyEx(r, dark, NULL, &dst, tilt, &pin, SDL_FLIP_NONE);
      if (d < 1) {                                     /* se ilumina al llegar bajo la lámpara */
        SDL_SetTextureAlphaMod(lit, (Uint8)(255 * (1 - d) * (1 - d)));
        SDL_RenderCopyEx(r, lit, NULL, &dst, tilt, &pin, SDL_FLIP_NONE);
        SDL_SetTextureAlphaMod(lit, 255);
      }
    }
  }
  darkroom_beam(r);                                  /* haz por delante de todo */
  if (g_dr_beam) { SDL_Rect bd = { CX - BEAM_W / 2, 0, BEAM_W, BEAM_H }; SDL_RenderCopy(r, g_dr_beam, NULL, &bd); }
  /* pie de foto */
  draw_text(r, f->serif_mid, shown->name, CX, UI_H - 128, warm, 1, 900);
  snprintf(buf, sizeof(buf), "%s  ·  %s%s%s", shown->title_id, CAT_LABEL[shown->category],
           shown->version[0] ? "  ·  v" : "", shown->version);
  draw_text(r, f->small, buf, CX, UI_H - 84, (SDL_Color){ 0x96, 0x8C, 0x7D, 255 }, 1, 900);
  SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
}

/* =====================================================================
 * Diseño 5: Clásico. Fila de iconos arriba, el elegido más grande, y el
 * arte del juego de fondo. Admite carpetas (se gestionan desde Opciones).
 * ===================================================================== */
#define ROW_Y     116
#define ROW_SMALL 92
#define ROW_BIG   150
#define ROW_GAP   16

static float row_size(int i, float scroll) {
  float k = 1 - fabsf(i - scroll);
  return ROW_SMALL + (ROW_BIG - ROW_SMALL) * (k > 0 ? k : 0);
}

static void draw_classic(SDL_Renderer *r, const theme_t *t, const fonts_t *f, const view_t *v,
                         const anim_t *a, const game_t *shown, int vert) {
  /* vert = 1: «Clásico vertical» (0.72), la fila es una columna a la izquierda */
  float e = ease_out(a->disc);
  const float VS = vert ? 0.82f : 1.0f;              /* iconos algo menores en vertical */
  SDL_Color white = { 255, 255, 255, 255 };
  const game_t *cur = v->items[v->sel];
  char buf[96];

  for (int x = 0; x < 900; x += 2)                     /* sombra izquierda para el texto */
    fill_rrect(r, x, 0, 2, UI_H, 0, with_alpha(t->bg, (int)(190 * (1 - x / 900.0f))));
  if (!vert)
    for (int y = 0; y < 300; y += 2)                   /* y arriba, para la fila */
      fill_rrect(r, 0, y, UI_W, 2, 0, with_alpha(t->bg, (int)(110 * (1 - y / 300.0f))));

  if (v->folder[0]) {                                  /* ruta dentro de una carpeta */
    static const char *tabs[] = { "Juegos", "Apps", "Homebrew", "Sistema" };
    int x = 48;
    x += draw_text(r, f->small, tabs[v->tab], x, 84, t->text_dim, 0, 0) + 10;
    x += draw_text(r, f->small, "›", x, 84, t->text_dim, 0, 0) + 10;
    x += draw_text(r, f->small, v->folder, x, 84, t->accent, 0, 0) + 18;
    draw_text(r, f->tiny, "○ salir de la carpeta", x, 86, t->text_dim, 0, 0);
  }

  /* posiciones de la fila: tamaños según la cercanía a la selección animada */
  const float start = vert ? 112 : 48;
  float pos = start, sel_x = start;
  int first = 0;
  for (int i = 0; i < v->count; i++) {
    if (i == (int)(a->scroll + 0.5f)) sel_x = pos;
    pos += row_size(i, a->scroll) * VS + ROW_GAP;
  }
  float shift = sel_x - start - (vert ? 2 : 3) * (ROW_SMALL * VS + ROW_GAP);
  if (shift < 0) shift = 0;
  pos = start - shift;
  for (int i = 0; i < v->count; i++) {
    float sz = row_size(i, a->scroll) * VS;
    if (pos + sz < 0) { pos += sz + ROW_GAP; first = i + 1; continue; }
    if (pos > (vert ? UI_H : UI_W)) break;
    const game_t *g = v->items[i];
    int d = (int)sz, x = vert ? 48 + (int)((ROW_BIG * VS - sz) / 2) : (int)pos, y = vert ? (int)pos : ROW_Y;
    int rad = d * 20 / ROW_SMALL;
    int selected = i == v->sel;
    if (rad > d * 30 / ROW_BIG) rad = d * 30 / ROW_BIG;
    fill_rrect(r, x + 4, y + 10, d, d, rad, with_alpha(t->bg, 120));
    if (g->is_folder) {                                /* carpeta: cristal con 4 iconos */
      glass(r, t, x, y, d, d, rad);
      int pad = d / 10, gap = d / 18, m = (d - 2 * pad - gap) / 2;
      for (int k = 0; k < 4 && k < g->members; k++) {
        if (!g->mini[k]) continue;
        SDL_Rect dst = { x + pad + (k % 2) * (m + gap), y + pad + (k / 2) * (m + gap), m, m };
        SDL_RenderCopy(r, g->mini[k], NULL, &dst);
      }
      if (!vert) draw_text(r, f->tiny, g->name, x, y + d + 8, selected ? t->accent : t->text, 0, d + 40);
    } else if (g->category == CAT_SYSTEM) {
      glass(r, t, x, y, d, d, rad);
      float s = d / 240.0f;
      if (!strcmp(g->title_id, "RESCAN")) icon_rescan(r, x + d / 2.0f, y + d / 2.0f, s * 1.1f, t->accent);
      else icon_home(r, x + d / 2.0f, y + d / 2.0f + 4 * s, s * 1.1f, t->accent);
    } else {
      SDL_Texture *tex = g->tile ? g->tile : g->icon;
      float grow = vert ? 1 - fabsf(i - a->scroll) : 0;  /* 0.73: en vertical el elegido se estira */
      if (grow > 0.02f) {
        int dw = d + (int)(d * 0.95f * grow);
        SDL_Rect dst = { x, y, dw, d };
        SDL_Texture *art = g == shown ? library_art_of(g) : NULL;
        if (tex) draw_cover(r, tex, dst);
        if (art) {                                      /* el arte del juego aparece al estirarse */
          SDL_SetTextureAlphaMod(art, (Uint8)(255 * grow));
          draw_cover(r, art, dst);
          SDL_SetTextureAlphaMod(art, 255);
        }
        outline_rrect(r, x, y, dw, d, rad, with_alpha(white, 50));
        d = dw;                                         /* el marco de selección abarca la tarjeta */
      } else {
        if (tex) { SDL_Rect dst = { x, y, d, d }; SDL_RenderCopy(r, tex, NULL, &dst); }
        outline_rrect(r, x, y, d, d, rad, with_alpha(white, 50));
      }
    }
    if (selected) {
      int sw = d, sh = vert ? (int)sz : d;
      for (int k = 0; k < 3; k++)
        outline_rrect(r, x - 5 - k, y - 5 - k, sw + 10 + 2 * k, sh + 10 + 2 * k, rad + 5 + k, t->accent);
    }
    pos += (vert ? sz : sz) + ROW_GAP;
  }
  (void)first;

  /* datos del elegido */
  int L = vert ? 330 : 48, y = (vert ? 250 : 330) + (int)((1 - e) * 14);
  g_text_alpha = (int)(255 * e);
  if (cur->is_folder) {
    snprintf(buf, sizeof(buf), "CARPETA  ·  %d %s", cur->members,
             v->tab == CAT_GAME ? (cur->members == 1 ? "JUEGO" : "JUEGOS") : "ELEMENTOS");
    draw_text(r, f->tiny, buf, L, y, t->text_dim, 0, 0);
    draw_text(r, f->hero, cur->name, L, y + 20, t->text, 0, 700);
  } else {
    snprintf(buf, sizeof(buf), "%s%s%s", CAT_LABEL[shown->category],
             shown->version[0] ? "  ·  v" : "", shown->version);
    draw_text(r, f->tiny, buf, L, y, t->text_dim, 0, 0);
    if (shown->logo) {
      SDL_Rect box = { L, y + 20, 520, 96 };
      SDL_SetTextureAlphaMod(shown->logo, g_text_alpha);
      draw_fit(r, shown->logo, box);
      SDL_SetTextureAlphaMod(shown->logo, 255);
    } else {
      char lines[3][96];
      int nl = wrap_text(f->hero, shown->name, 700, lines);
      for (int i = 0; i < nl && i < 2; i++) draw_text(r, f->hero, lines[i], L, y + 18 + i * 56, t->text, 0, 720);
    }
  }
  g_text_alpha = 255;

  /* botones: 0.81 abajo a la derecha (encima de la guía del mando si se ve); se pueden ocultar */
  if (v->hide_btns) return;
  const char *main_lbl = cur->is_folder ? "Abrir carpeta" : cur->category == CAT_GAME ? "Jugar" : "Abrir";
  int bw = text_w(f->body, main_lbl) + 84;
  int ow = text_w(f->body, "OPTIONS  Opciones") + 48;
  int by = v->hide_pad ? UI_H - 24 - 48 : UI_H - 24 - 112 - 16 - 48;
  int bx = UI_W - 48 - ow - 12 - bw;
  if (!cur->is_folder && cur->fav) draw_text(r, f->small, "★ Favorito", bx - 14, by + 15, t->accent, 2, 0);
  fill_rrect(r, bx, by, bw, 48, 24, t->accent);
  draw_glyph(r, BTN_X, bx + 34, by + 24, 7, t->bg);
  draw_text(r, f->body, main_lbl, bx + 52, by + 14, t->bg, 0, 0);
  glass(r, t, bx + bw + 12, by, ow, 48, 24);
  draw_text(r, f->body, "OPTIONS  Opciones", bx + bw + 12 + ow / 2, by + 14, t->text, 1, 0);
}

/* =====================================================================
 * Pantalla completa
 * ===================================================================== */

#ifdef LM_NATIVE
void lm_trace(const char *s);
static int ui_frames;
#define UT(m) do { if (ui_frames < 2) lm_trace("dibujo: " m); } while (0)
#else
#define UT(m) do { } while (0)
#endif
void ui_draw(SDL_Renderer *r, const theme_t *t, const fonts_t *f,
             const view_t *v, const anim_t *a) {
  UT("empieza");
  set_color(r, t->bg);
  SDL_RenderClear(r);

  if (v->count == 0) {
    g_blur = NULL;
    UT("vacio: pestanas...");
    draw_tabs(r, t, f, v, a);                       /* sin juegos: siempre a la vista */
    UT("vacio: estado...");
    draw_status(r, t, f, v);
    UT("vacio: textos...");
    draw_text(r, f->title, "Nada en esta pestaña", UI_W / 2, UI_H / 2 - 30, t->text, 1, 0);
    draw_text(r, f->body, "Cambia de pestaña con L1 / R1", UI_W / 2, UI_H / 2 + 20, t->text_dim, 1, 0);
    UT("vacio: mando...");
    if (!v->hide_pad) draw_controller(r, t, f, a);
    UT("vacio: fin");
#ifdef LM_NATIVE
    ui_frames++;
#endif
    if (v->opts_open) draw_options(r, t, f, v);
    return;
  }

  const game_t *shown = v->items[a->shown < v->count ? a->shown : v->sel];
  g_blur = t->art_alpha > 0 ? library_bg_blur() : NULL;
  g_art_alpha = t->art_alpha;
  g_glass_tint = t->glass_tint;
  g_glass_blur = t->glass_blur;
  g_glass_style = t->glass_style;

  UT("fondo...");
  int wall = t->bg_mode != BG_ART && bg_draw(r, 0);   /* fondo propio o animado */
  SDL_Texture *bg = library_bg_art(), *prev = library_bg_prev();
  if (wall) {                                          /* arte del juego encima, suave */
    SDL_Rect full = { 0, 0, UI_W, UI_H };
    if (bg && t->art_alpha > 0) {
      SDL_SetTextureAlphaMod(bg, (Uint8)(t->art_alpha * library_bg_fade()));
      draw_cover(r, bg, full);
      SDL_SetTextureAlphaMod(bg, 255);
    }
    fill_rrect(r, 0, 0, UI_W, UI_H, 0, with_alpha(t->bg, 70));
  } else if ((bg || prev) && t->art_alpha > 0) {      /* fondo con fundido entre juegos */
    SDL_Rect full = { 0, 0, UI_W, UI_H };
    float fade = library_bg_fade();
    if (prev) {
      SDL_SetTextureAlphaMod(prev, bg ? 255 : (Uint8)(255 * (1 - fade)));
      draw_cover(r, prev, full);
      SDL_SetTextureAlphaMod(prev, 255);
    }
    if (bg) {
      SDL_SetTextureAlphaMod(bg, prev ? (Uint8)(255 * fade) : 255);
      draw_cover(r, bg, full);
      SDL_SetTextureAlphaMod(bg, 255);
    }
    fill_rrect(r, 0, 0, UI_W, UI_H, 0, with_alpha(t->bg, 255 - t->art_alpha));
  }

  UT("diseno...");
  switch (t->layout) {
    case 1:  draw_editorial(r, t, f, v, a, shown); break;
    case 2:  draw_constellation(r, t, f, v, a, shown); break;
    case 3:  draw_solar(r, t, f, v, a, shown); break;
    case 4:  draw_classic(r, t, f, v, a, shown, 0); break;
    case 7:  draw_classic(r, t, f, v, a, shown, 1); break;
    case 5:  draw_wheel(r, t, f, v, a, shown); break;
    case 6:  draw_darkroom(r, t, f, v, a, shown); break;
    default: draw_orbit(r, t, f, v, a, shown); break;
  }

  UT("pestanas...");
  if (!v->hide_tabs || (v->tabs_flash && SDL_TICKS_PASSED(v->tabs_flash, SDL_GetTicks())))
    draw_tabs(r, t, f, v, a);
  if (!v->opts_open) {               /* con Opciones abierto, nada detrás del cristal */
    UT("estado...");
    draw_status(r, t, f, v);
    UT("mando...");
    if (!v->hide_pad) draw_controller(r, t, f, a);
  }
  UT("contador...");

  if (v->status) draw_text(r, f->small, v->status, 48, UI_H - 40, t->accent, 0, 0);
  else {
    char cnt[48];
    snprintf(cnt, sizeof(cnt), "%d de %d", v->sel + 1, v->count);
    int w = draw_text(r, f->small, cnt, 48, UI_H - 40, t->text_dim, 0, 0);
    draw_text(r, f->tiny, "Salir: mantén L2 + R2", 48 + w + 24, UI_H - 38, t->text_dim, 0, 0);
  }

  UT("fin");
#ifdef LM_NATIVE
  ui_frames++;
#endif
  if (v->exit_hold > 0) {                             /* aviso de salida con barra */
    int w = 380, h = 92, x = (UI_W - w) / 2, y = (UI_H - h) / 2;
    float p = v->exit_hold > 1 ? 1 : v->exit_hold;
    fill_rrect(r, 0, 0, UI_W, UI_H, 0, with_alpha(t->bg, (int)(190 * p)));
    glass(r, t, x, y, w, h, 22);
    draw_text(r, f->body, "Saliendo de LauncherMount…", x + w / 2, y + 20, t->text, 1, 0);
    fill_rrect(r, x + 32, y + 58, w - 64, 8, 4, with_alpha(t->text, 40));
    fill_rrect(r, x + 32, y + 58, (int)((w - 64) * p), 8, 4, t->accent);
  }

  if (v->opts_open) draw_options(r, t, f, v);
}
