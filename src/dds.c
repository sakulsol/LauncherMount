/* LauncherMount - fondos en .dds (0.87)
 *
 * Algunos títulos (p. ej. ProsperoEden) solo traen pic0.dds / pic1.dds, sin
 * PNG. Se decodifican BC1/BC2/BC3/BC7 (bcdec, MIT) o BGRA/RGBA sin comprimir
 * y se reducen al vuelo a un máximo de `maxw` de ancho para no gastar memoria
 * (un 4K BC7 son 8 MB comprimidos y 33 MB descomprimidos).
 */
#include "dds.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BCDEC_IMPLEMENTATION
#include "bcdec.h"

enum { F_NONE, F_BC1, F_BC2, F_BC3, F_BC7, F_BGRA, F_RGBA };

static uint32_t rd32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

SDL_Surface *dds_load_scaled(const char *path, int maxw) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  rewind(f);
  if (n < 128 || n > 96L * 1024 * 1024) { fclose(f); return NULL; }
  unsigned char *b = malloc((size_t)n);
  if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); fclose(f); return NULL; }
  fclose(f);
  SDL_Surface *out = NULL;
  if (memcmp(b, "DDS ", 4)) goto done;
  int h = (int)rd32(b + 12), w = (int)rd32(b + 16);
  uint32_t pf_flags = rd32(b + 80), four = rd32(b + 84), bpp = rd32(b + 88), rmask = rd32(b + 92);
  size_t off = 128;
  int fmt = F_NONE;
  if (pf_flags & 4) {                                   /* FourCC */
    if (!memcmp(b + 84, "DX10", 4)) {
      uint32_t dx = rd32(b + 128);
      off = 148;
      if (dx == 98 || dx == 99) fmt = F_BC7;
      else if (dx == 71 || dx == 72) fmt = F_BC1;
      else if (dx == 74 || dx == 75) fmt = F_BC2;
      else if (dx == 77 || dx == 78) fmt = F_BC3;
      else if (dx == 87 || dx == 88 || dx == 91) fmt = F_BGRA;
      else if (dx == 28 || dx == 29) fmt = F_RGBA;
    } else if (!memcmp(b + 84, "DXT1", 4)) fmt = F_BC1;
    else if (!memcmp(b + 84, "DXT3", 4)) fmt = F_BC2;
    else if (!memcmp(b + 84, "DXT5", 4)) fmt = F_BC3;
    (void)four;
  } else if (bpp == 32) fmt = rmask == 0x00FF0000 ? F_BGRA : F_RGBA;
  if (fmt == F_NONE || w < 4 || h < 4 || w > 8192 || h > 8192) goto done;

  int fct = (w + maxw - 1) / maxw;
  if (fct < 1) fct = 1;
  int ow = w / fct, oh = h / fct;
  int bw = (w + 3) / 4, bh = (h + 3) / 4;
  size_t blk = fmt == F_BC1 ? 8 : 16;
  size_t need = (fmt == F_BGRA || fmt == F_RGBA) ? (size_t)w * h * 4 : (size_t)bw * bh * blk;
  if (off + need > (size_t)n) goto done;

  out = SDL_CreateRGBSurfaceWithFormat(0, ow, oh, 32, SDL_PIXELFORMAT_ARGB8888);
  uint32_t *acc = calloc((size_t)ow * 4, sizeof(uint32_t));
  unsigned char *strip = malloc((size_t)bw * 4 * 4 * 4);   /* 4 filas RGBA */
  if (!out || !acc || !strip) { if (out) SDL_FreeSurface(out); out = NULL; free(acc); free(strip); goto done; }
  int cur = -1, cnt = 0;
  for (int by = 0; by < bh; by++) {
    const unsigned char *src = b + off;
    int rows = 4;
    if (fmt == F_BGRA || fmt == F_RGBA) {
      for (int r = 0; r < 4; r++) {
        int y = by * 4 + r;
        if (y >= h) { rows = r; break; }
        const unsigned char *s = src + (size_t)y * w * 4;
        unsigned char *d = strip + (size_t)r * bw * 16;
        for (int x = 0; x < w; x++) {
          if (fmt == F_BGRA) { d[4 * x] = s[4 * x + 2]; d[4 * x + 1] = s[4 * x + 1]; d[4 * x + 2] = s[4 * x]; }
          else { d[4 * x] = s[4 * x]; d[4 * x + 1] = s[4 * x + 1]; d[4 * x + 2] = s[4 * x + 2]; }
          d[4 * x + 3] = 255;
        }
      }
    } else {
      const unsigned char *row = src + (size_t)by * bw * blk;
      int pitch = bw * 16;
      for (int bx = 0; bx < bw; bx++) {
        unsigned char *d = strip + bx * 16;
        const unsigned char *s = row + (size_t)bx * blk;
        switch (fmt) {
          case F_BC1: bcdec_bc1(s, d, pitch); break;
          case F_BC2: bcdec_bc2(s, d, pitch); break;
          case F_BC3: bcdec_bc3(s, d, pitch); break;
          default:    bcdec_bc7(s, d, pitch); break;
        }
      }
      if (by * 4 + 4 > h) rows = h - by * 4;
    }
    for (int r = 0; r < rows; r++) {
      int y = by * 4 + r, oy = y / fct;
      if (oy >= oh) break;
      if (oy != cur) {
        if (cur >= 0 && cnt) {
          uint32_t *o = (uint32_t *)((uint8_t *)out->pixels + (size_t)cur * out->pitch);
          int div = cnt * fct;
          for (int x = 0; x < ow; x++)
            o[x] = 0xFF000000u | (acc[4 * x] / div) << 16 | (acc[4 * x + 1] / div) << 8 | (acc[4 * x + 2] / div);
        }
        memset(acc, 0, (size_t)ow * 4 * sizeof(uint32_t));
        cur = oy; cnt = 0;
      }
      const unsigned char *s = strip + (size_t)r * bw * 16;
      for (int x = 0; x < ow * fct; x++) {
        int ox = x / fct;
        acc[4 * ox] += s[4 * x]; acc[4 * ox + 1] += s[4 * x + 1]; acc[4 * ox + 2] += s[4 * x + 2];
      }
      cnt++;
    }
  }
  if (cur >= 0 && cnt) {
    uint32_t *o = (uint32_t *)((uint8_t *)out->pixels + (size_t)cur * out->pitch);
    int div = cnt * fct;
    for (int x = 0; x < ow; x++)
      o[x] = 0xFF000000u | (acc[4 * x] / div) << 16 | (acc[4 * x + 1] / div) << 8 | (acc[4 * x + 2] / div);
  }
  free(acc); free(strip);
done:
  free(b);
  return out;
}
