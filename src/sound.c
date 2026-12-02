/* LauncherMount - sonidos de interfaz y música de fondo (SDL2_mixer)
 *
 * Los efectos son originales: se sintetizan al arrancar según el estilo
 * (Cristal, Minimal, Retro). Si existe /data/launchermount/sounds/<nombre>.wav
 * (move, tab, open, back) se usa ese en su lugar.
 * La música son los .mp3/.ogg/.wav de /data/launchermount/music, en bucle por la lista.
 */
#include "sound.h"
#include "at9dec.h"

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

/* ---------- 0.86: música de cada juego (snd0.at9) ----------
 * Al quedarse quieto sobre un juego, se decodifica su snd0.at9 en un hilo
 * (LibAtrac9) y suena en bucle en el canal 0 con fundido; la música del
 * launcher baja mientras tanto y vuelve al salir.
 * 0.87: si el juego no trae snd0 suena un fondo por defecto: el del usuario
 * (/data/launchermount/sounds/juego.ogg|mp3|wav) o uno ambiental sintetizado. */
#define PREV_CH      0
#define PREV_DELAY   700          /* ms quieto antes de cargar */
#define PREV_MAX_SEC 60           /* tope de memoria: 60 s ≈ 11 MB */
#define MIRROR_META  "/data/launchermount/mirror/appmeta"

static int music_vol_set = MIX_MAX_VOLUME * 4 / 10, music_vol_now = -1;
static char prev_want[16], prev_play[16], prev_job[16];
static Uint32 prev_since;
static SDL_Thread *prev_thr;
static SDL_atomic_t prev_done;
static short *prev_pcm_new, *prev_pcm;
static int prev_bytes_new;
static Mix_Chunk *prev_chunk;           /* el del juego (se libera) */
static Mix_Chunk *def_chunk;            /* el de por defecto (se queda) */
static short *def_pcm;
static int def_tried;

/* fondo ambiental propio: acordes suaves La m - Fa - Do - Sol, 16 s en bucle */
static short *synth_ambient(int *bytes) {
  const int secs = 16, n = secs * RATE;
  static const int prog[4][4] = { {57,60,64,69}, {53,57,60,65}, {48,55,60,64}, {55,59,62,67} };
  float *mix = calloc((size_t)n, sizeof(float));
  short *out = malloc((size_t)n * 4);
  if (!mix || !out) { free(mix); free(out); return NULL; }
  for (int k = 0; k < 4; k++) {
    int s0 = k * 4 * RATE, len = (int)(5.5f * RATE);
    for (int j = 0; j < 5; j++) {
      int m = j < 4 ? prog[k][j] : prog[k][0] - 12;
      float f = 440.0f * powf(2.0f, (m - 69) / 12.0f), amp = j < 4 ? 0.055f : 0.09f;
      float w = 2 * (float)M_PI * f / RATE;
      for (int i = 0; i < len; i++) {
        float t = i / (float)RATE;
        float env = (t < 1.2f ? t / 1.2f : 1) * (t > 4 ? expf(-(t - 4) / 0.6f) : 1);
        mix[(s0 + i) % n] += amp * env * (sinf(w * i) + 0.15f * sinf(2 * w * i));
      }
    }
  }
  float peak = 0;
  for (int i = 0; i < n; i++) if (fabsf(mix[i]) > peak) peak = fabsf(mix[i]);
  float g = peak > 0 ? 0.45f / peak : 0;
  for (int i = 0; i < n; i++) {
    short v = (short)(mix[i] * g * 32767);
    out[2 * i] = v; out[2 * i + 1] = mix[(i + n - RATE / 80) % n] * g * 32767;  /* algo de amplitud estéreo */
  }
  free(mix);
  *bytes = n * 4;
  return out;
}

static Mix_Chunk *default_chunk(void) {
  static const char *ext[] = { "ogg", "mp3", "wav", "flac" };
  char path[160];
  if (def_tried) return def_chunk;
  def_tried = 1;
  for (int i = 0; i < 4 && !def_chunk; i++) {
    snprintf(path, sizeof(path), SOUND_DIR "/juego.%s", ext[i]);
    def_chunk = Mix_LoadWAV(path);
  }
  if (!def_chunk) {
    int bytes = 0;
    if ((def_pcm = synth_ambient(&bytes))) def_chunk = Mix_QuickLoad_RAW((Uint8 *)def_pcm, (Uint32)bytes);
  }
  return def_chunk;
}

static int prev_worker(void *arg) {
  char path[160];
  (void)arg;
  prev_pcm_new = NULL; prev_bytes_new = 0;
  snprintf(path, sizeof(path), MIRROR_META "/%s/snd0.at9", prev_job);
  FILE *f = fopen(path, "rb");
  if (f) {
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    unsigned char *buf = (n > 0 && n < 64L * 1024 * 1024) ? malloc((size_t)n) : NULL;
    if (buf && fread(buf, 1, (size_t)n, f) == (size_t)n) {
      short *pcm = NULL; int smp = 0, ch = 0, rate = 0;
      if (!at9_decode(buf, (size_t)n, &pcm, &smp, &ch, &rate) && rate == RATE && smp > 0) {
        if (smp > PREV_MAX_SEC * RATE) smp = PREV_MAX_SEC * RATE;
        if (ch == 1) {                                  /* mono -> estéreo */
          short *st = malloc((size_t)smp * 4);
          if (st) for (int i = 0; i < smp; i++) st[2 * i] = st[2 * i + 1] = pcm[i];
          free(pcm); pcm = st;
        }
        if (pcm) {
          for (int i = 0; i < 2400 && i < smp; i++) {   /* evita el clic al repetir el bucle */
            float k = i / 2400.0f;
            pcm[2 * i] = (short)(pcm[2 * i] * k); pcm[2 * i + 1] = (short)(pcm[2 * i + 1] * k);
            int j = smp - 1 - i;
            pcm[2 * j] = (short)(pcm[2 * j] * k); pcm[2 * j + 1] = (short)(pcm[2 * j + 1] * k);
          }
          prev_pcm_new = pcm; prev_bytes_new = smp * 4;
        }
      } else free(pcm);
    }
    free(buf);
    fclose(f);
  }
  SDL_AtomicSet(&prev_done, 1);
  return 0;
}

static void prev_free_if_idle(void) {
  if (prev_play[0] && !Mix_Playing(PREV_CH)) {
    if (prev_chunk) { Mix_FreeChunk(prev_chunk); prev_chunk = NULL; }
    free(prev_pcm); prev_pcm = NULL;
    prev_play[0] = 0;
  }
}

void sound_game_preview(const char *tid, int on) {
  Uint32 now = SDL_GetTicks();
  if (!opened) return;
  if (!on || !tid) tid = "";
  if (strcmp(tid, prev_want)) {                       /* cambio de juego */
    snprintf(prev_want, sizeof(prev_want), "%s", tid);
    prev_since = now;
    if (Mix_Playing(PREV_CH) && strcmp(prev_play, prev_want)) Mix_FadeOutChannel(PREV_CH, 350);
  }
  prev_free_if_idle();
  /* termina un trabajo en curso */
  if (prev_thr && SDL_AtomicGet(&prev_done)) {
    SDL_WaitThread(prev_thr, NULL); prev_thr = NULL;
    if (!strcmp(prev_job, prev_want) && !Mix_Playing(PREV_CH)) {
      Mix_Chunk *c = NULL;
      if (prev_pcm_new) {
        prev_pcm = prev_pcm_new; prev_pcm_new = NULL;
        c = prev_chunk = Mix_QuickLoad_RAW((Uint8 *)prev_pcm, (Uint32)prev_bytes_new);
      } else c = default_chunk();                       /* sin snd0: el de por defecto */
      if (c && Mix_FadeInChannel(PREV_CH, c, -1, 900) >= 0) snprintf(prev_play, sizeof(prev_play), "%s", prev_job);
      else {
        if (prev_chunk) { Mix_FreeChunk(prev_chunk); prev_chunk = NULL; }
        free(prev_pcm); prev_pcm = NULL;
      }
    } else if (!strcmp(prev_job, prev_want)) prev_since = now;   /* aún sonando el anterior: reintenta */
    free(prev_pcm_new); prev_pcm_new = NULL;
  }
  /* arranca la carga tras un momento quieto */
  if (!prev_thr && prev_want[0] && strcmp(prev_play, prev_want) && !Mix_Playing(PREV_CH) &&
      now - prev_since > PREV_DELAY) {
    snprintf(prev_job, sizeof(prev_job), "%s", prev_want);
    SDL_AtomicSet(&prev_done, 0);
    prev_thr = SDL_CreateThread(prev_worker, "snd0", NULL);
  }
  /* la música del launcher se aparta mientras suena la del juego */
  {
    int target = Mix_Playing(PREV_CH) ? 0 : music_vol_set;
    if (music_vol_now < 0) music_vol_now = target;
    if (music_vol_now < target) { music_vol_now += 2; if (music_vol_now > target) music_vol_now = target; }
    if (music_vol_now > target) { music_vol_now -= 4; if (music_vol_now < target) music_vol_now = target; }
    Mix_VolumeMusic(music_vol_now);
  }
}

/* ---------- API ---------- */

int sound_init(void) {
  if (SDL_InitSubSystem(SDL_INIT_AUDIO)) return -1;
  Mix_Init(MIX_INIT_MP3 | MIX_INIT_OGG | MIX_INIT_FLAC);
  if (Mix_OpenAudio(RATE, AUDIO_S16SYS, 2, 1024)) return -1;
  Mix_AllocateChannels(8);
  Mix_ReserveChannels(1);                      /* 0.86: canal 0 = música del juego */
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
  music_vol_set = music_vol * MIX_MAX_VOLUME / 10;
  Mix_Volume(PREV_CH, music_vol_set ? music_vol_set : MIX_MAX_VOLUME / 3);
  if (!Mix_Playing(PREV_CH)) Mix_VolumeMusic(music_vol_set);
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
  Mix_HaltChannel(PREV_CH);
  if (prev_thr) SDL_WaitThread(prev_thr, NULL);
  if (prev_chunk) Mix_FreeChunk(prev_chunk);
  if (def_chunk) Mix_FreeChunk(def_chunk);
  free(prev_pcm); free(prev_pcm_new); free(def_pcm);
  Mix_HaltMusic();
  if (music) Mix_FreeMusic(music);
  for (int i = 0; i < SFX_N; i++) { if (sfx[i]) Mix_FreeChunk(sfx[i]); free(sfx_pcm[i]); }
  Mix_CloseAudio();
  Mix_Quit();
  opened = 0;
}
