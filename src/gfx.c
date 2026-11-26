/* Aurora Launcher - imágenes generadas al cargar */
#include "gfx.h"
#include <math.h>
#include <stdlib.h>

#define FMT SDL_PIXELFORMAT_ARGB8888

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static Uint32 argb(int a, int r, int g, int b) {
  return ((Uint32)clampf(a, 0, 255) << 24) | ((Uint32)clampf(r, 0, 255) << 16) |
         ((Uint32)clampf(g, 0, 255) << 8) | (Uint32)clampf(b, 0, 255);
}

SDL_Surface *gfx_scaled(SDL_Surface *src, int w, int h) {
  SDL_Surface *conv, *dst;
  if (!src) return NULL;
  if (!(conv = SDL_ConvertSurfaceFormat(src, FMT, 0))) return NULL;
  dst = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, FMT);
  if (dst) {
    SDL_SetSurfaceBlendMode(conv, SDL_BLENDMODE_NONE);
    SDL_BlitScaled(conv, NULL, dst, NULL);
  }
  SDL_FreeSurface(conv);
  return dst;
}

SDL_Surface *gfx_round(SDL_Surface *src, int size) {
  SDL_Surface *s = gfx_scaled(src, size, size);
  float R = size / 2.0f;
  if (!s) return NULL;
  SDL_LockSurface(s);
  for (int y = 0; y < size; y++) {
    Uint32 *row = (Uint32 *)((Uint8 *)s->pixels + y * s->pitch);
    for (int x = 0; x < size; x++) {
      float dx = x + 0.5f - R, dy = y + 0.5f - R;
      float cover = clampf(R - sqrtf(dx * dx + dy * dy), 0, 1);
      Uint32 p = row[x];
      row[x] = ((Uint32)((p >> 24) * cover) << 24) | (p & 0xFFFFFF);
    }
  }
  SDL_UnlockSurface(s);
  return s;
}

SDL_Surface *gfx_rounded(SDL_Surface *src, int size, int rad) {
  SDL_Surface *s = gfx_scaled(src, size, size);
  if (!s) return NULL;
  SDL_LockSurface(s);
  for (int y = 0; y < size; y++) {
    Uint32 *row = (Uint32 *)((Uint8 *)s->pixels + y * s->pitch);
    for (int x = 0; x < size; x++) {
      float dx = fabsf(x + 0.5f - size / 2.0f) - (size / 2.0f - rad);
      float dy = fabsf(y + 0.5f - size / 2.0f) - (size / 2.0f - rad);
      if (dx <= 0 || dy <= 0) continue;
      float cover = clampf(rad - sqrtf(dx * dx + dy * dy), 0, 1);
      Uint32 p = row[x];
      row[x] = ((Uint32)((p >> 24) * cover) << 24) | (p & 0xFFFFFF);
    }
  }
  SDL_UnlockSurface(s);
  return s;
}

SDL_Surface *gfx_disc(SDL_Surface *label, int size) {
  SDL_Surface *out = SDL_CreateRGBSurfaceWithFormat(0, size, size, 32, FMT);
  SDL_Surface *lab = label ? gfx_scaled(label, size, size) : NULL;
  float R = size / 2.0f;
  if (!out) return NULL;

  SDL_LockSurface(out);
  if (lab) SDL_LockSurface(lab);
  for (int y = 0; y < size; y++) {
    Uint32 *row = (Uint32 *)((Uint8 *)out->pixels + y * out->pitch);
    Uint32 *lrow = lab ? (Uint32 *)((Uint8 *)lab->pixels + y * lab->pitch) : NULL;
    for (int x = 0; x < size; x++) {
      float dx = x + 0.5f - R, dy = y + 0.5f - R;
      float d = sqrtf(dx * dx + dy * dy), r = d / R;
      float th = atan2f(dy, dx);
      float edge = clampf(R - d, 0, 1);              /* borde exterior suavizado */
      float hole = clampf(d - R * 0.065f, 0, 1);      /* agujero central suavizado */
      int a = 255, cr, cg, cb;

      if (r < 0.13f) {                 /* plástico transparente */
        cr = 205; cg = 208; cb = 218; a = 110;
      } else if (r < 0.30f) {          /* anillo plateado */
        int b = 185 + (int)(25 * sinf(th * 2));
        cr = b; cg = b; cb = b + 8;
        if (r > 0.285f) { cr -= 70; cg -= 70; cb -= 70; }
      } else if (r < 0.95f) {          /* zona impresa */
        if (lrow) {
          Uint32 p = lrow[x];
          cr = (p >> 16) & 0xFF; cg = (p >> 8) & 0xFF; cb = p & 0xFF;
        } else { cr = 46; cg = 63; cb = 92; }
        float sheen = 0.88f + 0.12f * sinf(th * 2 + 0.6f);
        cr *= sheen; cg *= sheen; cb *= sheen;
      } else {                         /* borde irisado */
        cr = 200 + (int)(40 * sinf(3 * th));
        cg = 200 + (int)(40 * sinf(3 * th + 2.1f));
        cb = 212 + (int)(40 * sinf(3 * th + 4.2f));
      }
      row[x] = argb((int)(a * edge * hole), cr, cg, cb);
    }
  }
  if (lab) { SDL_UnlockSurface(lab); SDL_FreeSurface(lab); }
  SDL_UnlockSurface(out);
  return out;
}

/* Desenfoque de caja en una superficie ARGB pequeña (horizontal + vertical). */
static void box_blur(Uint32 *px, int w, int h, int rad) {
  Uint32 *tmp = malloc((size_t)w * h * 4);
  if (!tmp) return;
  for (int pass = 0; pass < 2; pass++) {
    Uint32 *in = pass ? tmp : px, *out = pass ? px : tmp;
    int len = pass ? h : w, lines = pass ? w : h;
    for (int l = 0; l < lines; l++) {
      for (int i = 0; i < len; i++) {
        int r = 0, g = 0, b = 0, n = 0;
        for (int k = -rad; k <= rad; k++) {
          int j = i + k < 0 ? 0 : i + k >= len ? len - 1 : i + k;
          Uint32 c = pass ? in[j * w + l] : in[l * w + j];
          r += (c >> 16) & 0xFF; g += (c >> 8) & 0xFF; b += c & 0xFF; n++;
        }
        Uint32 v = 0xFF000000u | ((Uint32)(r / n) << 16) | ((Uint32)(g / n) << 8) | (Uint32)(b / n);
        if (pass) out[i * w + l] = v; else out[l * w + i] = v;
      }
    }
  }
  free(tmp);
}

SDL_Surface *gfx_blur(SDL_Surface *src, int out_w, int out_h) {
  const int sw = 480, sh = 270;   /* resolución alta = desenfoque suave */
  SDL_Surface *small = gfx_scaled(src, sw, sh), *out;
  if (!small) return NULL;
  SDL_LockSurface(small);
  box_blur((Uint32 *)small->pixels, sw, sh, 2);
  out = SDL_CreateRGBSurfaceWithFormat(0, out_w, out_h, 32, FMT);
  if (out) {                      /* ampliación bilineal para que no se vean bloques */
    Uint32 *sp = (Uint32 *)small->pixels, *dp;
    SDL_LockSurface(out);
    for (int y = 0; y < out_h; y++) {
      float fy = (y + 0.5f) * sh / out_h - 0.5f;
      int y0 = fy < 0 ? 0 : (int)fy, y1 = y0 + 1 < sh ? y0 + 1 : sh - 1;
      float ty = fy - y0; if (ty < 0) ty = 0;
      dp = (Uint32 *)((Uint8 *)out->pixels + y * out->pitch);
      for (int x = 0; x < out_w; x++) {
        float fx = (x + 0.5f) * sw / out_w - 0.5f;
        int x0 = fx < 0 ? 0 : (int)fx, x1 = x0 + 1 < sw ? x0 + 1 : sw - 1;
        float tx = fx - x0; if (tx < 0) tx = 0;
        Uint32 a = sp[y0 * sw + x0], b = sp[y0 * sw + x1], c = sp[y1 * sw + x0], d = sp[y1 * sw + x1];
        Uint32 v = 0xFF000000u;
        for (int sh2 = 0; sh2 <= 16; sh2 += 8) {
          float top = ((a >> sh2) & 0xFF) * (1 - tx) + ((b >> sh2) & 0xFF) * tx;
          float bot = ((c >> sh2) & 0xFF) * (1 - tx) + ((d >> sh2) & 0xFF) * tx;
          v |= (Uint32)(top * (1 - ty) + bot * ty) << sh2;
        }
        dp[x] = v;
      }
    }
    SDL_UnlockSurface(out);
  }
  SDL_UnlockSurface(small);
  SDL_FreeSurface(small);
  return out;
}

int gfx_luminance(SDL_Surface *src) {
  SDL_Surface *s = gfx_scaled(src, 64, 36);
  long sum = 0;
  if (!s) return -1;
  SDL_LockSurface(s);
  for (int y = 0; y < 36; y++) {
    Uint32 *row = (Uint32 *)((Uint8 *)s->pixels + y * s->pitch);
    for (int x = 0; x < 64; x++) {
      Uint32 c = row[x];
      sum += (299 * ((c >> 16) & 0xFF) + 587 * ((c >> 8) & 0xFF) + 114 * (c & 0xFF)) / 1000;
    }
  }
  SDL_UnlockSurface(s);
  SDL_FreeSurface(s);
  return (int)(sum / (64 * 36));
}
