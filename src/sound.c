/* LauncherMount - sonidos de interfaz y música de fondo (SDL2_mixer)
 *
 * Los efectos son originales: se sintetizan al arrancar según el estilo
 * (Cristal, Minimal, Retro). Si existe /data/launchermount/sounds/<nombre>.wav
 * (move, tab, open, back) se usa ese en su lugar.
 * La música son los .mp3/.ogg/.wav de /data/launchermount/music, en bucle por la lista.
 */
#include "sound.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <SDL2/SDL.h>
#include <SDL2/SDL_mixer.h>

#define RATE      48000
#define SOUND_DIR "/data/launchermount/sounds"
#define MUSIC_DIR "/data/launchermount/music"
#define MAX_SONGS 64

static const char *SFX_FILES[SFX_N] = { "move", "tab", "open", "back" };

static int opened;
static Mix_Chunk *sfx[SFX_N];
static Sint16 *sfx_pcm[SFX_N];
static int style = -1;

static char songs[MAX_SONGS][128];
static int n_songs, song_cur = -1, music_on;
static Mix_Music *music;

/* ---------- síntesis ---------- */

typedef struct { float f0, f1, dur, decay; int wave; float vol; float f2; } tone_t;

/* wave: 0 seno, 1 cuadrada, 2 triángulo, 3 ruido filtrado */
static Sint16 *synth(const tone_t *t, int ntones, Uint32 *bytes) {
  float total = 0;
  for (int i = 0; i < ntones; i++) if (t[i].dur > total) total = t[i].dur;
  int n = (int)(total * RATE);
  Sint16 *pcm = calloc(n * 2, sizeof(Sint16));
  float noise = 0;
  unsigned seed = 1234;
  for (int s = 0; s < n; s++) {
    float tt = s / (float)RATE, acc = 0;
    for (int i = 0; i < ntones; i++) {
      if (tt > t[i].dur) continue;
      float p = tt / t[i].dur;
      float f = t[i].f0 + (t[i].f1 - t[i].f0) * p;
      float ph = 2 * (float)M_PI * f * tt, v;
      switch (t[i].wave) {
        case 1: v = sinf(ph) > 0 ? 0.6f : -0.6f; break;
        case 2: v = 2 / (float)M_PI * asinf(sinf(ph)); break;
        case 3: seed = seed * 1103515245u + 12345u;
                noise += (((seed >> 16) & 0x7FFF) / 16384.0f - 1 - noise) * (f / RATE * 6);
                v = noise * 2; break;
        default: v = sinf(ph) + (t[i].f2 > 0 ? 0.35f * sinf(ph * t[i].f2) : 0);
      }
      float env = expf(-tt * t[i].decay) * (tt < 0.004f ? tt / 0.004f : 1);
      acc += v * env * t[i].vol;
    }
    if (acc > 1) acc = 1;
    if (acc < -1) acc = -1;
    pcm[s * 2] = pcm[s * 2 + 1] = (Sint16)(acc * 26000);
  }
  *bytes = n * 2 * sizeof(Sint16);
  return pcm;
}

static void make_style(int st) {
  /* move, tab, open, back */
  static const tone_t crystal[SFX_N][3] = {
    { { 2200, 2200, 0.12f, 38, 0, 0.30f, 2.76f } },
    { { 900, 1900, 0.20f, 14, 3, 0.35f, 0 }, { 1600, 1600, 0.18f, 22, 0, 0.12f, 2.0f } },
    { { 1320, 1320, 0.55f, 6, 0, 0.30f, 2.0f }, { 1980, 1980, 0.50f, 7, 0, 0.20f, 0 }, { 2640, 2640, 0.40f, 9, 0, 0.10f, 0 } },
    { { 700, 520, 0.16f, 24, 0, 0.35f, 1.5f } },
  };
  static const tone_t minimal[SFX_N][3] = {
    { { 1400, 1400, 0.05f, 90, 0, 0.18f, 0 } },
    { { 1100, 1300, 0.08f, 50, 0, 0.20f, 0 } },
    { { 880, 880, 0.22f, 16, 0, 0.25f, 0 }, { 1320, 1320, 0.22f, 18, 0, 0.12f, 0 } },
    { { 600, 600, 0.07f, 60, 0, 0.22f, 0 } },
  };
  static const tone_t retro[SFX_N][3] = {
    { { 1760, 1760, 0.04f, 30, 1, 0.20f, 0 } },
    { { 660, 1320, 0.10f, 12, 1, 0.20f, 0 } },
    { { 523, 523, 0.10f, 4, 1, 0.20f, 0 }, { 0, 0, 0, 0, 0, 0, 0 } },
    { { 440, 220, 0.12f, 10, 1, 0.20f, 0 } },
  };
  const tone_t (*set)[3] = st == 0 ? crystal : st == 1 ? minimal : retro;
  for (int i = 0; i < SFX_N; i++) {
    char path[160];
    if (sfx[i]) { Mix_FreeChunk(sfx[i]); sfx[i] = NULL; }
    free(sfx_pcm[i]); sfx_pcm[i] = NULL;
    snprintf(path, sizeof(path), SOUND_DIR "/%s.wav", SFX_FILES[i]);
    if ((sfx[i] = Mix_LoadWAV(path))) continue;               /* el del usuario, si hay */
    int nt = 0;
    while (nt < 3 && set[i][nt].dur > 0) nt++;
    if (st == 2 && i == SFX_OPEN) {                            /* arpegio de 3 notas */
      static const tone_t arp[3] = { { 523, 523, 0.30f, 5, 1, 0.18f, 0 },
                                     { 659, 659, 0.30f, 5, 1, 0.0f, 0 },
                                     { 784, 784, 0.30f, 5, 1, 0.0f, 0 } };
      Uint32 bytes;
      sfx_pcm[i] = synth(arp, 1, &bytes);
      int step = RATE / 14;                                    /* sube de nota cada 70 ms */
      for (int s = 0; s < (int)(bytes / 4); s++) {
        float tt = s / (float)RATE, f = s < step ? 523 : s < 2 * step ? 659 : 784;
        float v = sinf(2 * (float)M_PI * f * tt) > 0 ? 0.18f : -0.18f;
        v *= expf(-tt * 5);
        sfx_pcm[i][s * 2] = sfx_pcm[i][s * 2 + 1] = (Sint16)(v * 26000);
      }
      sfx[i] = Mix_QuickLoad_RAW((Uint8 *)sfx_pcm[i], bytes);
      continue;
    }
    Uint32 bytes;
    sfx_pcm[i] = synth(set[i], nt, &bytes);
    sfx[i] = Mix_QuickLoad_RAW((Uint8 *)sfx_pcm[i], bytes);
  }
}

/* ---------- música ---------- */

static void scan_music(void) {
  DIR *d = opendir(MUSIC_DIR);
  struct dirent *e;
  n_songs = 0;
  if (!d) return;
  while ((e = readdir(d)) && n_songs < MAX_SONGS) {
    const char *dot = strrchr(e->d_name, '.');
    if (e->d_name[0] == '.' || !dot) continue;
    if (!strcasecmp(dot, ".mp3") || !strcasecmp(dot, ".ogg") || !strcasecmp(dot, ".wav") ||
        !strcasecmp(dot, ".flac"))
      snprintf(songs[n_songs++], 128, "%s", e->d_name);
  }
  closedir(d);
  qsort(songs, n_songs, 128, (int (*)(const void *, const void *))strcasecmp);
}

static void play_song(int i) {
  char path[256];
  if (!n_songs) return;
  song_cur = (i % n_songs + n_songs) % n_songs;
  if (music) { Mix_HaltMusic(); Mix_FreeMusic(music); music = NULL; }
  snprintf(path, sizeof(path), MUSIC_DIR "/%s", songs[song_cur]);
  if ((music = Mix_LoadMUS(path))) Mix_PlayMusic(music, 1);
}

static void on_music_end(void) { /* se avanza desde sound_update, fuera del hilo de audio */ }

/* ---------- API ---------- */

int sound_init(void) {
  if (SDL_InitSubSystem(SDL_INIT_AUDIO)) return -1;
  Mix_Init(MIX_INIT_MP3 | MIX_INIT_OGG | MIX_INIT_FLAC);
  if (Mix_OpenAudio(RATE, AUDIO_S16SYS, 2, 1024)) return -1;
  Mix_AllocateChannels(8);
  Mix_HookMusicFinished(on_music_end);
  opened = 1;
  scan_music();
  return 0;
}

int sound_song_count(void) { return n_songs; }
const char *sound_song_name(int i) { return i >= 0 && i < n_songs ? songs[i] : "—"; }

void sound_config(int sfx_style, int sfx_vol, int music_mode, int music_vol) {
  if (!opened) return;
  if (sfx_style != style) { style = sfx_style; if (style < 3) make_style(style); }
  Mix_Volume(-1, sfx_vol * MIX_MAX_VOLUME / 10);
  Mix_VolumeMusic(music_vol * MIX_MAX_VOLUME / 10);
  /* music_mode: 0 sin música, 1 toda la carpeta en orden */
  if (music_mode && !music_on && n_songs) { music_on = 1; play_song(song_cur < 0 ? 0 : song_cur); }
  if (!music_mode && music_on) { music_on = 0; Mix_HaltMusic(); }
}

void sound_update(void) {
  if (opened && music_on && n_songs && !Mix_PlayingMusic()) play_song(song_cur + 1);
}

void sound_play(int which) {
  if (!opened || style >= 3 || which < 0 || which >= SFX_N || !sfx[which]) return;
  Mix_PlayChannel(-1, sfx[which], 0);
}

const char *sound_now_playing(void) {
  return music_on && song_cur >= 0 ? songs[song_cur] : NULL;
}

void sound_shutdown(void) {
  if (!opened) return;
  Mix_HaltMusic();
  if (music) Mix_FreeMusic(music);
  for (int i = 0; i < SFX_N; i++) { if (sfx[i]) Mix_FreeChunk(sfx[i]); free(sfx_pcm[i]); }
  Mix_CloseAudio();
  Mix_Quit();
  opened = 0;
}
