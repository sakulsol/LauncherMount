/* LauncherMount - fondos de pantalla
 *
 * Modos:
 *   BG_ART       el arte del juego seleccionado (el de siempre)
 *   BG_LIVE      animados de serie, dibujados por LauncherMount: aurora boreal y estrellas
 *   BG_IMAGE     imágenes propias (.png .jpg .bmp) de /data/launchermount/wallpapers
 *   BG_MOTION    animados propios (.gif .mp4 .webm .mkv .mov) de la misma carpeta
 *
 * Los vídeos se decodifican con FFmpeg en un hilo aparte, reducidos a 640x360,
 * y se repiten en bucle. Los GIF se cargan enteros (como mucho 240 fotogramas).
 */
#include "bg.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <SDL2/SDL_image.h>

#ifndef LM_NO_VIDEO          /* LM_NO_VIDEO: pruebas en PC sin FFmpeg */
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
#endif

#define WALL_DIR  "/data/launchermount/wallpapers"
#define MAX_FILES 64
#define LIVE_W    320
#define LIVE_H    180
#define VID_W     640
#define VID_H     360

static const char *LIVE_NAMES[] = { "Aurora boreal", "Estrellas" };
#define LIVE_N 2

static char images[MAX_FILES][128], motions[MAX_FILES][128];
static int  n_images, n_motions;
static char wall_dir[256] = WALL_DIR;

static int cur_mode = -1, cur_index = -1;
static float t_live;

/* imagen fija */
static SDL_Texture *still;

/* aurora boreal: lienzo pequeño que se escala a pantalla completa */
static SDL_Surface *live_surf;
static SDL_Texture *live_tex;

/* estrellas */
#define STARS 260
static struct { float x, y, z, tw; } stars[STARS];

/* GIF */
static SDL_Texture **gif_frames;
static int *gif_delays, gif_count, gif_cur;
static float gif_time;

/* vídeo */
static SDL_Thread *vid_thread;
static SDL_mutex  *vid_mtx;
static volatile int vid_quit;
static Uint8 *vid_buf;           /* RGBA VID_W x VID_H, lo escribe el hilo */
static int    vid_new;
static SDL_Texture *vid_tex;
static char   vid_path[256];

static int has_ext(const char *name, const char *const *exts) {
  const char *dot = strrchr(name, '.');
  if (!dot) return 0;
  for (; *exts; exts++) if (!strcasecmp(dot, *exts)) return 1;
  return 0;
}

static int cmp_names(const void *a, const void *b) { return strcasecmp(a, b); }

void bg_scan(void) {
  static const char *const IMG_EXT[] = { ".png", ".jpg", ".jpeg", ".bmp", NULL };
  static const char *const MOV_EXT[] = { ".gif", ".mp4", ".webm", ".mkv", ".mov", NULL };
  const char *env = getenv("LM_WALLPAPERS");
  DIR *d;
  struct dirent *e;
  if (env) snprintf(wall_dir, sizeof(wall_dir), "%s", env);
  n_images = n_motions = 0;
  if (!(d = opendir(wall_dir))) return;
  while ((e = readdir(d))) {
    if (e->d_name[0] == '.') continue;
    if (has_ext(e->d_name, IMG_EXT) && n_images < MAX_FILES)
      snprintf(images[n_images++], 128, "%s", e->d_name);
#ifndef LM_NO_VIDEO                 /* sin FFmpeg (app nativa) no se listan vídeos ni GIF */
    else if (has_ext(e->d_name, MOV_EXT) && n_motions < MAX_FILES)
      snprintf(motions[n_motions++], 128, "%s", e->d_name);
#endif
  }
  closedir(d);
  qsort(images, n_images, 128, cmp_names);
  qsort(motions, n_motions, 128, cmp_names);
}

int bg_count(int mode) {
  switch (mode) {
    case BG_LIVE:   return LIVE_N;
    case BG_IMAGE:  return n_images;
    case BG_MOTION: return n_motions;
    default:        return 0;
  }
}

const char *bg_name(int mode, int index) {
  if (index < 0 || index >= bg_count(mode)) return "—";
  switch (mode) {
    case BG_LIVE:   return LIVE_NAMES[index];
    case BG_IMAGE:  return images[index];
    case BG_MOTION: return motions[index];
    default:        return "—";
  }
}

/* ---------------- vídeo (FFmpeg) ---------------- */

#ifdef LM_NO_VIDEO
static int video_worker(void *unused) { return 0; }
#else
static int video_worker(void *unused) {
  AVFormatContext *fmt = NULL;
  AVCodecContext *cc = NULL;
  struct SwsContext *sws = NULL;
  AVPacket *pkt = av_packet_alloc();
  AVFrame *fr = av_frame_alloc();
  int stream = -1;
  Uint8 *rgba = malloc(VID_W * VID_H * 4);

  if (avformat_open_input(&fmt, vid_path, NULL, NULL) < 0) goto done;
  if (avformat_find_stream_info(fmt, NULL) < 0) goto done;
  stream = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
  if (stream < 0) goto done;
  {
    const AVCodec *codec = avcodec_find_decoder(fmt->streams[stream]->codecpar->codec_id);
    if (!codec || !(cc = avcodec_alloc_context3(codec))) goto done;
    avcodec_parameters_to_context(cc, fmt->streams[stream]->codecpar);
    cc->thread_count = 2;
    if (avcodec_open2(cc, codec, NULL) < 0) goto done;
  }

  AVRational tb = fmt->streams[stream]->time_base;
  Uint32 start = SDL_GetTicks();
  double first_pts = -1;

  while (!vid_quit) {
    int r = av_read_frame(fmt, pkt);
    if (r < 0) {                                    /* fin: vuelta al principio */
      av_seek_frame(fmt, stream, 0, AVSEEK_FLAG_BACKWARD);
      avcodec_flush_buffers(cc);
      start = SDL_GetTicks();
      first_pts = -1;
      continue;
    }
    if (pkt->stream_index != stream) { av_packet_unref(pkt); continue; }
    avcodec_send_packet(cc, pkt);
    av_packet_unref(pkt);
    while (!vid_quit && avcodec_receive_frame(cc, fr) == 0) {
      sws = sws_getCachedContext(sws, fr->width, fr->height, fr->format, VID_W, VID_H,
                                 AV_PIX_FMT_BGRA, SWS_BILINEAR, NULL, NULL, NULL);
      uint8_t *dst[1] = { rgba };
      int dst_ls[1] = { VID_W * 4 };
      sws_scale(sws, (const uint8_t *const *)fr->data, fr->linesize, 0, fr->height, dst, dst_ls);

      /* respeta el ritmo del vídeo */
      double pts = fr->best_effort_timestamp == AV_NOPTS_VALUE ? 0 : fr->best_effort_timestamp * av_q2d(tb);
      if (first_pts < 0) first_pts = pts;
      double due = (pts - first_pts) * 1000.0 - (SDL_GetTicks() - start);
      if (due > 0 && due < 1000) SDL_Delay((Uint32)due);

      SDL_LockMutex(vid_mtx);
      memcpy(vid_buf, rgba, VID_W * VID_H * 4);
      vid_new = 1;
      SDL_UnlockMutex(vid_mtx);
    }
  }

done:
  if (sws) sws_freeContext(sws);
  if (cc) avcodec_free_context(&cc);
  if (fmt) avformat_close_input(&fmt);
  av_frame_free(&fr);
  av_packet_free(&pkt);
  free(rgba);
  return 0;
}
#endif

static void video_stop(void) {
  if (vid_thread) {
    vid_quit = 1;
    SDL_WaitThread(vid_thread, NULL);
    vid_thread = NULL;
  }
  if (vid_tex) { SDL_DestroyTexture(vid_tex); vid_tex = NULL; }
  free(vid_buf);
  vid_buf = NULL;
}

/* ---------------- carga / descarga ---------------- */

static void unload(void) {
  if (still) { SDL_DestroyTexture(still); still = NULL; }
  if (live_tex) { SDL_DestroyTexture(live_tex); live_tex = NULL; }
  if (live_surf) { SDL_FreeSurface(live_surf); live_surf = NULL; }
  for (int i = 0; i < gif_count; i++) SDL_DestroyTexture(gif_frames[i]);
  free(gif_frames); free(gif_delays);
  gif_frames = NULL; gif_delays = NULL; gif_count = 0;
  video_stop();
}

static SDL_Texture *surface_to_tex(SDL_Renderer *r, SDL_Surface *s, int w, int h) {
  SDL_Surface *dst = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
  SDL_Texture *t = NULL;
  if (!dst) return NULL;
  /* recorte tipo "cover" para llenar la pantalla sin deformar */
  SDL_Rect src = { 0, 0, s->w, s->h };
  if ((float)s->w / s->h > (float)w / h) { src.w = s->h * w / h; src.x = (s->w - src.w) / 2; }
  else                                   { src.h = s->w * h / w; src.y = (s->h - src.h) / 2; }
  SDL_Surface *conv = SDL_ConvertSurfaceFormat(s, SDL_PIXELFORMAT_ARGB8888, 0);
  if (conv) {
    SDL_SetSurfaceBlendMode(conv, SDL_BLENDMODE_NONE);
    SDL_BlitScaled(conv, &src, dst, NULL);
    SDL_FreeSurface(conv);
    t = SDL_CreateTextureFromSurface(r, dst);
  }
  SDL_FreeSurface(dst);
  return t;
}

static void load(SDL_Renderer *r, int mode, int index) {
  char path[400];
  unload();
  t_live = 0;
  if (mode == BG_LIVE) {
    live_surf = SDL_CreateRGBSurfaceWithFormat(0, LIVE_W, LIVE_H, 32, SDL_PIXELFORMAT_ARGB8888);
    live_tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, LIVE_W, LIVE_H);
    if (live_tex) SDL_SetTextureScaleMode(live_tex, SDL_ScaleModeLinear);
    srand(7);
    for (int i = 0; i < STARS; i++) {
      stars[i].x = rand() % 1280; stars[i].y = rand() % 720;
      stars[i].z = 0.2f + (rand() % 100) / 125.0f; stars[i].tw = (rand() % 628) / 100.0f;
    }
  } else if (mode == BG_IMAGE && index < n_images) {
    snprintf(path, sizeof(path), "%s/%s", wall_dir, images[index]);
    SDL_Surface *s = IMG_Load(path);
    if (s) { still = surface_to_tex(r, s, 1280, 720); SDL_FreeSurface(s); }
  } else if (mode == BG_MOTION && index < n_motions) {
    snprintf(path, sizeof(path), "%s/%s", wall_dir, motions[index]);
    if (!strcasecmp(strrchr(path, '.'), ".gif")) {
      IMG_Animation *anim = IMG_LoadAnimation(path);
      if (anim) {
        gif_count = anim->count > 240 ? 240 : anim->count;
        gif_frames = calloc(gif_count, sizeof(*gif_frames));
        gif_delays = calloc(gif_count, sizeof(int));
        for (int i = 0; i < gif_count; i++) {
          gif_frames[i] = surface_to_tex(r, anim->frames[i], VID_W, VID_H);
          if (gif_frames[i]) SDL_SetTextureScaleMode(gif_frames[i], SDL_ScaleModeLinear);
          gif_delays[i] = anim->delays[i] > 10 ? anim->delays[i] : 100;
        }
        IMG_FreeAnimation(anim);
        gif_cur = 0; gif_time = 0;
      }
    } else {
      snprintf(vid_path, sizeof(vid_path), "%s", path);
      vid_buf = calloc(1, VID_W * VID_H * 4);
      vid_tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, VID_W, VID_H);
      if (vid_tex) SDL_SetTextureScaleMode(vid_tex, SDL_ScaleModeLinear);
      if (!vid_mtx) vid_mtx = SDL_CreateMutex();
      vid_quit = 0; vid_new = 0;
      vid_thread = SDL_CreateThread(video_worker, "lm-video", NULL);
    }
  }
}

void bg_select(SDL_Renderer *r, int mode, int index) {
  if (mode == cur_mode && index == cur_index) return;
  cur_mode = mode; cur_index = index;
  load(r, mode, index);
}

void bg_shutdown(void) { unload(); }

/* ---------------- animados de serie ---------------- */

static void draw_aurora(SDL_Renderer *r) {
  if (!live_surf || !live_tex) return;
  float t = t_live;
  Uint32 *px = live_surf->pixels;
  int pitch = live_surf->pitch / 4;
  for (int x = 0; x < LIVE_W; x++) {
    float fx = x / (float)LIVE_W;
    /* centro y brillo de tres cortinas de luz */
    float c[3], b[3];
    c[0] = 0.30f + 0.08f * sinf(fx * 6.0f + t * 0.35f) + 0.04f * sinf(fx * 17.0f - t * 0.6f);
    c[1] = 0.45f + 0.10f * sinf(fx * 4.5f - t * 0.27f + 1.7f) + 0.03f * sinf(fx * 23.0f + t * 0.8f);
    c[2] = 0.62f + 0.07f * sinf(fx * 7.5f + t * 0.42f + 3.1f);
    b[0] = 0.55f + 0.45f * sinf(fx * 9.0f + t * 0.9f);
    b[1] = 0.55f + 0.45f * sinf(fx * 5.0f - t * 0.7f + 2.0f);
    b[2] = 0.50f + 0.50f * sinf(fx * 11.0f + t * 0.5f + 4.0f);
    for (int y = 0; y < LIVE_H; y++) {
      float fy = y / (float)LIVE_H;
      float rr = 6 + 10 * fy, gg = 8 + 6 * fy, bb = 18 + 14 * fy;       /* cielo nocturno */
      static const float col[3][3] = { { 30, 220, 160 }, { 50, 130, 255 }, { 150, 90, 250 } };
      for (int k = 0; k < 3; k++) {
        float d = (fy - c[k]) / 0.11f;
        float i = 1 - d * d;
        if (i <= 0) continue;
        i *= b[k] * (fy < c[k] ? 1.0f : 0.55f);                       /* rayos hacia arriba */
        rr += col[k][0] * i * 0.55f; gg += col[k][1] * i * 0.55f; bb += col[k][2] * i * 0.55f;
      }
      if (rr > 255) rr = 255;
      if (gg > 255) gg = 255;
      if (bb > 255) bb = 255;
      px[y * pitch + x] = 0xFF000000u | ((Uint32)rr << 16) | ((Uint32)gg << 8) | (Uint32)bb;
    }
  }
  SDL_UpdateTexture(live_tex, NULL, live_surf->pixels, live_surf->pitch);
  SDL_RenderCopy(r, live_tex, NULL, NULL);
}

static void draw_stars(SDL_Renderer *r, float dt) {
  for (int y = 0; y < 720; y += 4) {                               /* degradado del cielo */
    int k = y * 24 / 720;
    SDL_SetRenderDrawColor(r, 6 + k / 3, 8 + k / 3, 20 + k, 255);
    SDL_Rect band = { 0, y, 1280, 4 };
    SDL_RenderFillRect(r, &band);
  }
  for (int i = 0; i < STARS; i++) {
    stars[i].x -= dt * 14 * stars[i].z;                            /* deriva lenta */
    if (stars[i].x < 0) { stars[i].x += 1280; stars[i].y = rand() % 720; }
    float tw = 0.6f + 0.4f * sinf(t_live * 2.2f + stars[i].tw);
    int a = (int)(255 * stars[i].z * tw);
    if (a > 255) a = 255;
    SDL_SetRenderDrawColor(r, 225, 232, 255, a);
    int x = (int)stars[i].x, y = (int)stars[i].y;
    SDL_RenderDrawPoint(r, x, y);
    if (stars[i].z > 0.8f) {
      SDL_RenderDrawPoint(r, x + 1, y);
      SDL_RenderDrawPoint(r, x, y + 1);
    }
  }
  /* estrella fugaz cada ~9 s */
  float ph = fmodf(t_live, 9.0f);
  if (ph < 0.9f) {
    float p = ph / 0.9f;
    int x0 = 900 - (int)(p * 500), y0 = 80 + (int)(p * 180);
    for (int k = 0; k < 40; k++) {
      SDL_SetRenderDrawColor(r, 255, 255, 255, (Uint8)((40 - k) * 5 * (1 - p)));
      SDL_RenderDrawPoint(r, x0 + k * 2, y0 - k);
    }
  }
}

/* ---------------- dibujo ---------------- */

int bg_draw(SDL_Renderer *r, float unused) {
  static Uint32 last;
  Uint32 now = SDL_GetTicks();
  float dt = last ? (now - last) / 1000.0f : 0;
  SDL_Rect full = { 0, 0, 1280, 720 };
  if (dt > 0.1f) dt = 0.1f;
  last = now;
  t_live += dt;
  switch (cur_mode) {
    case BG_LIVE:
      if (cur_index == 1) draw_stars(r, dt); else draw_aurora(r);
      return 1;
    case BG_IMAGE:
      if (!still) return 0;
      SDL_RenderCopy(r, still, NULL, &full);
      return 1;
    case BG_MOTION:
      if (gif_count) {
        gif_time += dt * 1000;
        while (gif_time >= gif_delays[gif_cur]) { gif_time -= gif_delays[gif_cur]; gif_cur = (gif_cur + 1) % gif_count; }
        if (gif_frames[gif_cur]) SDL_RenderCopy(r, gif_frames[gif_cur], NULL, &full);
        return 1;
      }
      if (vid_tex) {
        SDL_LockMutex(vid_mtx);
        if (vid_new) { SDL_UpdateTexture(vid_tex, NULL, vid_buf, VID_W * 4); vid_new = 0; }
        SDL_UnlockMutex(vid_mtx);
        SDL_RenderCopy(r, vid_tex, NULL, &full);
        return 1;
      }
      return 0;
    default:
      return 0;
  }
}
