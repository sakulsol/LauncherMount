/* Aurora Install - registra el icono "LauncherMount" (AURA00001) en el menú de
 * la PS5. Los ficheros los sube antes instalar-icono.bat por FTP.
 * Basado en samples/install_app/payload.c de ps5-payload-sdk (John Törnblom, GPL-3.0). */
#include <stdio.h>
#include <string.h>

#define TITLE_ID "AURA00001"

int sceAppInstUtilInitialize(void);
int sceAppInstUtilAppInstallTitleDir(const char *, const char *, void *);
int sceKernelSendNotificationRequest(int, void *, size_t, int);

static void notify(const char *msg) {
  struct { char pad[0x2d]; char message[3075]; } n;
  FILE *f = fopen("/data/aurora/install.log", "a");
  memset(&n, 0, sizeof(n));
  snprintf(n.message, sizeof(n.message), "%s", msg);
  sceKernelSendNotificationRequest(0, &n, sizeof(n), 0);
  if (f) { fprintf(f, "%s\n", msg); fclose(f); }
  printf("%s\n", msg);
  fflush(stdout);
}

int main(void) {
  char msg[128];
  int err;
  printf("LauncherMount: instalando %s\n", TITLE_ID);
  notify("LauncherMount: instalando icono...");
  if ((err = sceAppInstUtilInitialize())) {
    snprintf(msg, sizeof(msg), "LauncherMount: sceAppInstUtilInitialize %x", err);
    notify(msg);
    return 1;
  }
  if ((err = sceAppInstUtilAppInstallTitleDir(TITLE_ID, "/user/app/", 0))) {
    snprintf(msg, sizeof(msg), "LauncherMount: no se pudo instalar el icono (%x)", err);
    notify(msg);
    return 1;
  }
  notify("LauncherMount: icono instalado en el menu");
  return 0;
}
