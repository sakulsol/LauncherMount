/* Decodificador de snd0.at9 (RIFF + ATRAC9) a PCM 16 bits entrelazado.
 * Usa LibAtrac9 (MIT, Alex Barney). */
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "libatrac9.h"
#include "at9dec.h"

static uint32_t rd32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const unsigned char *p) { return (uint16_t)(p[0] | p[1] << 8); }

int at9_decode(const unsigned char *buf, size_t len, short **pcm_out, int *samples_out, int *channels, int *rate) {
  if (len < 12 || memcmp(buf, "RIFF", 4) || memcmp(buf + 8, "WAVE", 4)) return -1;
  const unsigned char *cfg = NULL, *data = NULL;
  uint32_t data_len = 0, total = 0, delay = 0;
  int ch = 0, sr = 0;
  size_t off = 12;
  while (off + 8 <= len) {
    uint32_t sz = rd32(buf + off + 4);
    const unsigned char *c = buf + off + 8;
    if (off + 8 + sz > len) sz = (uint32_t)(len - off - 8);
    if (!memcmp(buf + off, "fmt ", 4) && sz >= 52) {
      ch = rd16(c + 2); sr = (int)rd32(c + 4);
      cfg = c + 44;                       /* WAVEFORMATEXTENSIBLE: tras GUID(16) + versión(4) */
    } else if (!memcmp(buf + off, "fact", 4) && sz >= 12) {
      total = rd32(c); delay = rd32(c + 8);
    } else if (!memcmp(buf + off, "data", 4)) {
      data = c; data_len = sz;
    }
    off += 8 + sz + (sz & 1);
  }
  if (!cfg || !data || ch < 1 || ch > 2) return -2;
  void *h = Atrac9GetHandle();
  if (!h) return -3;
  if (Atrac9InitDecoder(h, (unsigned char *)cfg)) { Atrac9ReleaseHandle(h); return -4; }
  Atrac9CodecInfo info;
  Atrac9GetCodecInfo(h, &info);
  int sfs = info.superframeSize, fis = info.framesInSuperframe, fsm = info.frameSamples;
  if (sfs <= 0 || fis <= 0 || fsm <= 0) { Atrac9ReleaseHandle(h); return -5; }
  size_t nsf = data_len / (size_t)sfs;
  size_t cap = nsf * (size_t)fis * (size_t)fsm;
  short *out = malloc(cap * (size_t)ch * sizeof(short) + 16);
  if (!out) { Atrac9ReleaseHandle(h); return -6; }
  size_t got = 0;
  int stop = 0;
  for (size_t s = 0; s < nsf && !stop; s++) {
    const unsigned char *p = data + s * (size_t)sfs;
    for (int f = 0; f < fis; f++) {
      int used = 0;
      if (Atrac9Decode(h, p, out + got * (size_t)ch, &used)) { stop = 1; break; }
      p += used; got += (size_t)fsm;
    }
  }
  Atrac9ReleaseHandle(h);
  size_t start = delay < got ? delay : 0;
  size_t n = got - start;
  if (total && total < n) n = total;
  if (start) memmove(out, out + start * (size_t)ch, n * (size_t)ch * sizeof(short));
  *pcm_out = out; *samples_out = (int)n; *channels = ch; *rate = sr;
  return 0;
}
