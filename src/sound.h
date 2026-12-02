/* LauncherMount - sonidos de interfaz y música de fondo */
#pragma once

enum { SFX_MOVE, SFX_TAB, SFX_OPEN, SFX_BACK, SFX_N };

int         sound_init(void);
/* sfx_style: 0 Cristal, 1 Minimal, 2 Retro, 3 sin sonido; volúmenes 0..10;
 * music_mode: 0 sin música, 1 la carpeta /data/launchermount/music en bucle */
void        sound_config(int sfx_style, int sfx_vol, int music_mode, int music_vol);
void        sound_play(int which);
void        sound_update(void);
int         sound_song_count(void);
const char *sound_song_name(int i);
const char *sound_now_playing(void);
/* 0.86: música del juego seleccionado (snd0.at9 del espejo). tid NULL o "" = ninguno.
 * on: activada en Opciones. Se llama cada fotograma; arranca tras un momento quieto. */
void        sound_game_preview(const char *tid, int on);
void        sound_shutdown(void);
