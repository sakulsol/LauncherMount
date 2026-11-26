/* Aurora Agent - payload en segundo plano que lanza los juegos
 *
 * Se carga una vez por el ELF loader (puerto 9021). Vigila
 * /data/aurora/launch.req; cuando aparece, cierra la app en primer plano
 * (la propia interfaz de Aurora) y abre el juego pedido.
 *
 * La secuencia de lanzamiento (usuario en primer plano, matar la bigapp,
 * sceSystemServiceLaunchApp) sigue la de ps5-payload-dev/websrv,
 * src/ps5/sys.c, de John Törnblom, GPL-3.0-or-later.
 */
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <time.h>

#include <ps5/kernel.h>

#define REQUEST "/data/aurora/launch.req"
#define NAME    "aurora-agent.elf"
#define AUTOSTART "/data/aurora/autostart"   /* si existe, abrir Aurora al arrancar */
#define AURORA_ELF "/data/homebrew/Aurora/aurora.elf"

typedef struct app_launch_ctx {
  uint32_t structsize;
  uint32_t user_id;
  uint32_t app_opt;
  uint64_t crash_report;
  uint32_t check_flag;
} app_launch_ctx_t;

int  sceUserServiceInitialize(void *);
int  sceUserServiceGetForegroundUser(uint32_t *user_id);
int  sceSystemServiceGetAppIdOfRunningBigApp(void);
int  sceSystemServiceKillApp(int app_id, int how, int reason, int core_dump);
int  sceSystemServiceLaunchApp(const char *title_id, char **argv, app_launch_ctx_t *ctx);
int  sceKernelSendNotificationRequest(int, void *, size_t, int);
int  sceAppInstUtilInitialize(void);
int  sceAppInstUtilAppInstallTitleDir(const char *, const char *, void *);

typedef struct {
  char pad[0x2d];
  char message[3075];
} notify_t;

static void notify(const char *msg) {
  notify_t n;
  memset(&n, 0, sizeof(n));
  snprintf(n.message, sizeof(n.message), "%s", msg);
  sceKernelSendNotificationRequest(0, &n, sizeof(n), 0);
}

/* Busca otro proceso con el mismo nombre de hilo (para no tener dos agentes). */
static pid_t find_other(const char *name) {
  int mib[4] = { 1, 14, 8, 0 };
  size_t size;
  uint8_t *buf;
  pid_t me = getpid(), found = -1;

  if (sysctl(mib, 4, 0, &size, 0, 0) || !(buf = malloc(size))) return -1;
  if (sysctl(mib, 4, buf, &size, 0, 0)) { free(buf); return -1; }
  for (uint8_t *p = buf; p < buf + size;) {
    int len = *(int *)p;
    pid_t pid = *(pid_t *)&p[72];
    if (!strcmp((char *)&p[447], name) && pid != me) found = pid;
    p += len;
  }
  free(buf);
  return found;
}

/* GET a websrv en 127.0.0.1:8080; devuelve el código HTTP o -1. */
static int http_local(const char *path) {
  struct sockaddr_in sa;
  char req[512], resp[64] = { 0 };
  int fd, code = -1;
  if ((fd = socket(AF_INET, SOCK_STREAM, 0)) < 0) return -1;
  memset(&sa, 0, sizeof(sa));
  sa.sin_family = AF_INET;
  sa.sin_port = htons(8080);
  sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) == 0) {
    snprintf(req, sizeof(req), "GET %s HTTP/1.0\r\nHost: 127.0.0.1\r\n\r\n", path);
    if (write(fd, req, strlen(req)) > 0 && read(fd, resp, sizeof(resp) - 1) > 12)
      code = atoi(resp + 9);   /* "HTTP/1.x NNN" */
  }
  close(fd);
  return code;
}

/* Segundos desde que arrancó la consola. */
static long uptime_s(void) {
  int mib[2] = { CTL_KERN, KERN_BOOTTIME };
  struct timeval bt;
  size_t len = sizeof(bt);
  if (sysctl(mib, 2, &bt, &len, NULL, 0)) return -1;
  return (long)(time(NULL) - bt.tv_sec);
}

#define HBLDR_AURORA "/hbldr?pipe=0&daemon=0&path=" AURORA_ELF \
                     "&cwd=/data/homebrew/Aurora&env=TMPDIR%3D/user/temp"

/* Icono "LauncherMount" del menú: su eboot (tools/door) se queda esperando con el
 * hilo "aurora-door". Al verlo, se cierra esa app y se abre Aurora. */
static void check_door(void) {
  static time_t last = 0;
  int app_id;
  if (find_other("aurora-door") <= 0 || time(NULL) - last < 5) return;
  last = time(NULL);
  if ((app_id = sceSystemServiceGetAppIdOfRunningBigApp()) > 0) {
    sceSystemServiceKillApp(app_id, -1, 0, 0);
    usleep(1200 * 1000);
  }
  if (http_local(HBLDR_AURORA) != 200) notify("Aurora: no se pudo abrir (¿websrv cargado?)");
}

/* Registra el icono "LauncherMount" (AURA00001) en el menú si sus ficheros ya
 * están en /user/app y aún no aparece en /user/appmeta. Igual que
 * samples/install_app de ps5-payload-sdk (John Törnblom, GPL-3.0). */
static void install_icon(void) {
  struct stat st;
  char msg[96];
  int err;
  if (stat("/user/app/AURA00001/sce_sys/param.json", &st)) return;
  if (!stat("/user/appmeta/AURA00001", &st)) return;
  if ((err = sceAppInstUtilInitialize()) ||
      (err = sceAppInstUtilAppInstallTitleDir("AURA00001", "/user/app/", 0)))
    snprintf(msg, sizeof(msg), "LauncherMount: no se pudo instalar el icono (%x)", err);
  else
    snprintf(msg, sizeof(msg), "LauncherMount: icono instalado en el menu");
  notify(msg);
  FILE *f = fopen("/data/aurora/install.log", "a");
  if (f) { fprintf(f, "%s\n", msg); fclose(f); }
}

/* Abre Aurora a través de websrv (que es quien le da pantalla). */
static void autostart(void) {
  struct stat st;
  long up = uptime_s();
  if (stat(AUTOSTART, &st) || stat(AURORA_ELF, &st)) return;
  if (up < 0 || up > 15 * 60) return;          /* solo justo después de arrancar */

  for (int i = 0; i < 90 && http_local("/version") != 200; i++) sleep(1);
  sleep(4);                                     /* deja terminar al autoloader */
  if (http_local(HBLDR_AURORA) != 200)
    notify("Aurora: no se pudo abrir al arrancar (¿websrv cargado?)");
}

static int launch_title(const char *title_id) {
  app_launch_ctx_t ctx = { 0 };
  char *argv[1] = { NULL };
  int app_id, err;

  if ((err = sceUserServiceGetForegroundUser(&ctx.user_id))) return err;

  if ((app_id = sceSystemServiceGetAppIdOfRunningBigApp()) > 0) {
    sceSystemServiceKillApp(app_id, -1, 0, 0);
    usleep(800 * 1000); /* dar tiempo a que se cierre */
  }
  return sceSystemServiceLaunchApp(title_id, argv, &ctx);
}

int main(void) {
  pid_t pid;

  syscall(SYS_thr_set_name, -1, NAME);
  while ((pid = find_other(NAME)) > 0) { kill(pid, SIGKILL); sleep(1); }

  if (sceUserServiceInitialize(0)) return 1;
  kernel_set_ucred_authid(-1, 0x4801000000000013L);
  mkdir("/data/aurora", 0755);

  notify("Aurora Agent activo");
  install_icon();
  autostart();

  for (;;) {
    char id[32] = { 0 };
    FILE *f = fopen(REQUEST, "r");
    if (f) {
      if (fgets(id, sizeof(id), f)) id[strcspn(id, "\r\n")] = 0;
      fclose(f);
      unlink(REQUEST);
      if (!strcmp(id, "EXIT")) {
        /* salir de Aurora: cerrar la app en primer plano devuelve al inicio */
        int app_id;
        usleep(300 * 1000);
        if ((app_id = sceSystemServiceGetAppIdOfRunningBigApp()) > 0)
          sceSystemServiceKillApp(app_id, -1, 0, 0);
      } else if (strlen(id) == 9) {
        usleep(300 * 1000); /* la interfaz está saliendo */
        if (launch_title(id) < 0) notify("Aurora: no se pudo abrir el juego");
      }
    }
    {
      static int tick = 0;
      if (++tick % 4 == 0) check_door();      /* una vez por segundo */
    }
    usleep(250 * 1000);
  }
  return 0;
}
