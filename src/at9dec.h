#pragma once
#include <stddef.h>
/* Decodifica un snd0.at9 (RIFF + ATRAC9) a PCM 16 bits entrelazado.
 * Devuelve 0 si va bien; *pcm_out se libera con free(). */
int at9_decode(const unsigned char *buf, size_t len, short **pcm_out, int *samples_out, int *channels, int *rate);
