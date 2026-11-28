/* LauncherMount - petición de lanzamiento al agente */
#pragma once

#define LM_DIR      "/data/launchermount"
#define LAUNCH_REQUEST  LM_DIR "/launch.req"

/* carpeta de la app: fuentes de serie (assets/) y theme.ini de serie.
 * 0.60: en la versión nativa es la propia app (LauncherMount.ffpkg, /app0). */
#ifdef LM_NATIVE
#define LM_APP_BASE "/app0"
#else
#define LM_APP_BASE "/data/homebrew/LauncherMount"
#endif

/* Escribe el title id en LAUNCH_REQUEST de forma atómica. 0 = OK. */
int launch_request(const char *title_id);
