/* Aurora Launcher - petición de lanzamiento al agente */
#pragma once

#define AURORA_DIR      "/data/aurora"
#define LAUNCH_REQUEST  AURORA_DIR "/launch.req"

/* Escribe el title id en LAUNCH_REQUEST de forma atómica. 0 = OK. */
int launch_request(const char *title_id);
