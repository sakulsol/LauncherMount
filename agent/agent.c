/* LauncherMount Agent - payload en segundo plano que lanza los juegos
 *
 * Se carga una vez por el ELF loader (puerto 9021). Vigila
 * /data/launchermount/launch.req; cuando aparece, cierra la app en primer plano
 * (la propia interfaz de LauncherMount) y abre el juego pedido.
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
#include <fcntl.h>

#include <ps5/kernel.h>
#include "pt.h"
#include "elfldr.h"

#define REQUEST "/data/launchermount/launch.req"
#define NAME    "lm-agent.elf"
#define AUTOSTART "/data/launchermount/autostart"   /* si existe, abrir LauncherMount al arrancar */
#define LM_ELF "/data/homebrew/LauncherMount/launchermount.elf"
#define NORETURN  "/data/launchermount/noreturn"    /* si existe, al salir del juego no se vuelve a LauncherMount */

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
int  sceSystemServiceLaunchWebBrowser(const char *uri, void *param);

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

#define HBLDR_LM "/hbldr?pipe=0&daemon=0&path=" LM_ELF \
                     "&cwd=/data/homebrew/LauncherMount&env=TMPDIR%3D/user/temp"

static int open_lm(void);

/* Icono "LauncherMount" del menú: su eboot (tools/door) se queda esperando con el
 * hilo "lm-door". Al verlo, se cierra esa app y se abre LauncherMount. */
static void check_door(void) {
  static time_t last = 0;
  int app_id;
  if (find_other("lm-door") <= 0 || time(NULL) - last < 5) return;
  last = time(NULL);
  if ((app_id = sceSystemServiceGetAppIdOfRunningBigApp()) > 0) {
    sceSystemServiceKillApp(app_id, -1, 0, 0);
    usleep(1200 * 1000);
  }
  if (open_lm()) notify("LauncherMount: no se pudo abrir (¿websrv cargado?)");
}

/* 0.64: la app nativa es LMNT00002. LMNT00001 quedó registrada por las versiones
 * anteriores (icono web, websrv) y como app nativa no veía /data. */
#define TILE_TID "LMNT00002"
static void log_line(const char *msg);
static int launch_title(const char *title_id);

/* Abre LauncherMount a través de websrv (que es quien le da pantalla). */
int sceSystemServiceGetAppTitleId(int app_id, char *title_id);
static void autostart(void) {
  struct stat st;
  long up = uptime_s();
  if (stat(AUTOSTART, &st)) return;                /* 0.66: ya no hace falta el ELF viejo */
  if (up < 0 || up > 15 * 60) return;          /* solo justo después de arrancar */
  /* 0.64: con la app nativa no hace falta esperar a websrv (antes se esperaba hasta
   * 90 s aquí, con el agente parado: si lo cargaba la propia app, no le contestaba) */
  if (!stat("/user/appmeta/" TILE_TID "/param.json", &st)) {
    /* 0.67: Payload Manager se queda abierto tras el autoload y tapaba LauncherMount.
     * El agente va el último del autoload: si al cargar hay en pantalla una app que no
     * es un juego ni LauncherMount (la de Payload Manager), se le dejan 3 s y se cierra. */
    {
      int app = sceSystemServiceGetAppIdOfRunningBigApp();
      char t[16] = { 0 };
      if (app > 0 && !sceSystemServiceGetAppTitleId(app, t) && strncmp(t, "PPSA", 4) &&
          strncmp(t, "CUSA", 4) && strncmp(t, TILE_TID, 9)) {
        char m[80];
        sleep(3);
        if (sceSystemServiceGetAppIdOfRunningBigApp() == app) {
          snprintf(m, sizeof(m), "autoarranque: se cierra %s (autoload terminado)", t);
          log_line(m);
          sceSystemServiceKillApp(app, -1, 0, 0);
          for (int i = 0; i < 30 && sceSystemServiceGetAppIdOfRunningBigApp() > 0; i++) usleep(100 * 1000);
        }
      }
    }
    /* 0.66: lanzarla antes de que kraken-mount la monte da error (0x80940033) en
     * pantalla: se espera a ver su eboot en /system_ex/app (máx. 60 s) y 2 s más */
    for (int i = 0; i < 300 && stat("/system_ex/app/" TILE_TID "/eboot.bin", &st); i++) {
      if (sceSystemServiceGetAppIdOfRunningBigApp() > 0) return;
      usleep(200 * 1000);
    }
    { char m[80]; snprintf(m, sizeof(m), "autoarranque: agente a los %ld s del arranque, imagen montada", uptime_s()); log_line(m); }
    usleep(500 * 1000);                          /* 0.67: antes 2 s */
    /* si aun así no arranca, se reintenta (máx. ~60 s) */
    for (int i = 0; i < 60; i++) {
      if (sceSystemServiceGetAppIdOfRunningBigApp() > 0) return;   /* ya hay app (p. ej. LauncherMount) */
      log_line("autoarranque: por el icono");
      if (launch_title(TILE_TID) >= 0) return;
      sleep(1);
    }
    log_line("autoarranque: el icono no arrancó");
    return;
  }
  if (stat(LM_ELF, &st)) return;

  for (int i = 0; i < 90 && http_local("/version") != 200; i++) sleep(1);
  sleep(4);                                     /* deja terminar al autoloader */
  /* Si ya hay una app abierta (LauncherMount desde su icono, un juego...), no
   * se toca: abrir LauncherMount la cerraría. */
  if (sceSystemServiceGetAppIdOfRunningBigApp() > 0) return;
  /* 0.58: con el icono instalado se arranca por él, como al pulsarlo
   * (check_tile lo cambia por LauncherMount). Abriéndolo directo con websrv,
   * el inicio de la PS5 ponía "Homebrew Launcher" el primero de la fila. */
  if (!stat("/user/appmeta/" TILE_TID, &st)) {
    log_line("autoarranque: por el icono");
    if (launch_title(TILE_TID) >= 0) return;
    log_line("autoarranque: el icono no arrancó, se usa websrv");
  }
  if (open_lm())
    notify("LauncherMount: no se pudo abrir al arrancar (¿websrv cargado?)");
}

static int killed_app = 0;      /* la LauncherMount cerrada al lanzar: no es el juego */

/* Cierra la bigapp (LauncherMount) y espera solo lo justo a que desaparezca (máx. 3 s),
 * en vez de un tiempo fijo: cuanto antes se lanza, menos se ve el menú de la PS5. */
static void kill_bigapp(void) {
  int app_id;
  killed_app = 0;
  if ((app_id = sceSystemServiceGetAppIdOfRunningBigApp()) <= 0) return;
  killed_app = app_id;
  sceSystemServiceKillApp(app_id, -1, 0, 0);
  for (int i = 0; i < 60 && sceSystemServiceGetAppIdOfRunningBigApp() == app_id; i++)
    usleep(50 * 1000);
  usleep(100 * 1000);
}

static void log_line(const char *msg);
static int launch_title(const char *title_id) {
  app_launch_ctx_t ctx = { 0 };
  char *argv[1] = { NULL };
  int err;

  if ((err = sceUserServiceGetForegroundUser(&ctx.user_id))) return err;

  /* 0.43: primero se lanza con LauncherMount aún en pantalla, para que la PS5
   * pase de una app a otra sin mostrar el inicio. Si no lo acepta, como antes:
   * cerrar LauncherMount y lanzar. */
  {
    int prev = sceSystemServiceGetAppIdOfRunningBigApp();
    char msg[96];
    killed_app = prev > 0 ? prev : 0;
    err = sceSystemServiceLaunchApp(title_id, argv, &ctx);
    snprintf(msg, sizeof(msg), "launch directo %s rc=0x%x", title_id, (unsigned)err);
    log_line(msg);
    if (err >= 0) return err;
    /* 0x80940010: la PS5 acepta el lanzamiento y cierra ella misma
     * LauncherMount (el juego aparece 4-10 s después): es un éxito */
    if ((unsigned)err == 0x80940010u) return 0;
    /* 0.44: la PS5 da error (0x8094000c) pero lanza el juego igualmente:
     * se espera hasta 4 s a que aparezca la bigapp nueva antes de reintentar */
    for (int i = 0; i < 40; i++) {
      int cur = sceSystemServiceGetAppIdOfRunningBigApp();
      if (cur > 0 && cur != prev) { log_line("launch directo: el juego arrancó"); return 0; }
      usleep(100 * 1000);
    }
  }
  kill_bigapp();
  if ((err = sceSystemServiceLaunchApp(title_id, argv, &ctx)) < 0) {
    usleep(700 * 1000);                         /* la app anterior aún se cerraba */
    err = sceSystemServiceLaunchApp(title_id, argv, &ctx);
  }
  if (err < 0) {                                /* ¿arrancó de todos modos? */
    for (int i = 0; i < 30; i++) {
      if (sceSystemServiceGetAppIdOfRunningBigApp() > 0) return 0;
      usleep(100 * 1000);
    }
  }
  return err;
}

/* ---- App anfitriona LMNT00001 (LauncherMount.ffpkg, montada por kraken-mount
 * o ShadowMount+): su eboot nativo solo espera. Al verla como bigapp, el agente
 * carga launchermount.elf dentro con el mismo método que hbldr de websrv (pt.c y
 * elfldr.c, GPL-3.0): así LauncherMount se abre como su propia app, sin
 * navegador ni "Homebrew Launcher". Sin la app, se sigue usando websrv. */
#define HOST_TID "LMNT00001"
int sceKernelGetAppInfo(pid_t pid, void *info);
int sceSystemServiceGetAppTitleId(int app_id, char *title_id);
int elfldr_set_cwd(pid_t pid, const char *cwd);
int elfldr_set_procname(pid_t pid, const char *name);
int elfldr_set_environ(pid_t pid, char **envp);
int elfldr_set_heap_size(pid_t pid, ssize_t size);
static void log_line(const char *msg);

static int app_is(int app, const char *tid) {
  char t[16] = { 0 };
  return app > 0 && !sceSystemServiceGetAppTitleId(app, t) && !strncmp(t, tid, 9);
}

/* 0.39: la carga en la app propia queda DESACTIVADA (0.38 reinició la PS5).
 * Solo se activa a mano creando /data/launchermount/host_on. */
static int host_on(void) { struct stat st; return !stat("/data/launchermount/host_on", &st); }

/* 0.42: LauncherMount se abre siempre con websrv (con este jailbreak no se
 * puede crear una app del sistema propia; lmldr.c queda sin usar). */
static char return_tid[16] = TILE_TID;   /* 0.63: la app nativa que pidió el lanzamiento */
static int open_lm(void) {
  struct stat st;
  if (strcmp(return_tid, TILE_TID)) {
    char p[96];
    int app = sceSystemServiceGetAppIdOfRunningBigApp();
    snprintf(p, sizeof(p), "/user/appmeta/%s/param.json", return_tid);
    if (!stat(p, &st)) {
      if (app_is(app, return_tid)) return 0;
      if (launch_title(return_tid) >= 0) return 0;
    }
  }
  /* 0.60: LauncherMount es la propia app LMNT00001 (LauncherMount.ffpkg): se abre
   * como cualquier app. Sin ella instalada, como antes: websrv. */
  if (!stat("/user/appmeta/" TILE_TID "/param.json", &st)) {
    int app = sceSystemServiceGetAppIdOfRunningBigApp();
    if (app_is(app, TILE_TID)) return 0;
    if (launch_title(TILE_TID) >= 0) return 0;
    log_line("open_lm: " TILE_TID " no arrancó, se usa websrv");
  }
  return http_local(HBLDR_LM) != 200;
}

static uint8_t *read_all(const char *path) {
  FILE *f = fopen(path, "rb");
  uint8_t *buf = NULL;
  long n;
  if (!f) return NULL;
  if (!fseek(f, 0, SEEK_END) && (n = ftell(f)) > 0 && !fseek(f, 0, SEEK_SET) &&
      (buf = malloc(n)) && fread(buf, 1, n, f) != (size_t)n) { free(buf); buf = NULL; }
  fclose(f);
  return buf;
}

static pid_t pid_of_app(int app) {
  int mib[4] = { 1, 14, 8, 0 };
  size_t size;
  uint8_t *buf;
  pid_t found = -1;
  if (sysctl(mib, 4, 0, &size, 0, 0) || !(buf = malloc(size))) return -1;
  if (!sysctl(mib, 4, buf, &size, 0, 0))
    for (uint8_t *p = buf; p < buf + size;) {
      int len = *(int *)p;
      pid_t pid = *(pid_t *)&p[72];
      struct { uint32_t app_id; uint32_t pad; uint64_t unk; char title_id[16]; char rest[0x80]; } ai;
      memset(&ai, 0, sizeof(ai));
      if (pid > 0 && !sceKernelGetAppInfo(pid, &ai) && (int)ai.app_id == app && (found < 0 || pid < found))
        found = pid;
      if (len <= 0) break;
      p += len;
    }
  free(buf);
  return found;
}

static int host_app = 0;        /* app anfitriona en la que ya está LauncherMount */
static int lm_app;

static int inject_lm(pid_t pid) {
  char *envp[] = { "TMPDIR=/user/temp", NULL };
  /* prueba: /data/launchermount/test.elf, si existe, en lugar de LauncherMount */
  struct stat st;
  int test = !stat("/data/launchermount/test.elf", &st);
  uint8_t *elf = read_all(test ? "/data/launchermount/test.elf" : LM_ELF);
  if (test) log_line("host: usando /data/launchermount/test.elf");
  int rc = -1;
  if (!elf) { log_line("host: no se puede leer launchermount.elf"); return -1; }
  if (pt_attach(pid)) { log_line("host: pt_attach falló"); free(elf); return -1; }
  elfldr_raise_privileges(pid);
  {
    /* como hbldr: sin límite de memoria de la libc (LauncherMount reserva mucho) */
    char msg[64];
    snprintf(msg, sizeof(msg), "host: heap rc=%d", elfldr_set_heap_size(pid, -1));
    log_line(msg);
  }
  elfldr_set_procname(pid, "launchermount.elf");
  elfldr_set_environ(pid, envp);
  elfldr_set_cwd(pid, "/data/homebrew/LauncherMount");
  if (!elfldr_exec(pid, elf)) rc = 0;               /* elfldr_exec suelta el proceso */
  else { log_line("host: elfldr_exec falló"); pt_detach(pid, SIGKILL); }
  free(elf);
  return rc;
}

/* Cada 0,1 s: si la bigapp es LMNT00001 y aún no tiene LauncherMount, se le carga
 * (tras 0,5 s, para que su eboot haya llegado a su bucle de espera). */
static void check_host(void) {
  static int seen = 0, ticks = 0, other = 0;
  char msg[80];
  pid_t pid;
  int app;
  if (!host_on()) return;
  app = sceSystemServiceGetAppIdOfRunningBigApp();
  if (app <= 0 || app == host_app || app == other) { if (app <= 0) seen = 0; return; }
  if (app != seen) {
    if (!app_is(app, HOST_TID)) { other = app; return; }
    seen = app; ticks = 0;
    return;
  }
  if (++ticks < 5) return;
  host_app = app;                                   /* un solo intento por app */
  if ((pid = pid_of_app(app)) <= 0) { log_line("host: no se encuentra el proceso"); return; }
  snprintf(msg, sizeof(msg), "host: cargando LauncherMount en 0x%x (pid %d)", app, pid);
  log_line(msg);
  if (inject_lm(pid)) {
    notify("LauncherMount: no se pudo cargar en su app");
    sceSystemServiceKillApp(app, -1, 0, 0);
    return;
  }
  lm_app = app;
}

/* Vuelta a LauncherMount al salir del juego que se lanzó desde ella.
 * Tras lanzar, se espera (hasta 90 s) a que el juego sea la bigapp; luego,
 * en cuanto deja de haber bigapp (dos comprobaciones seguidas, 0,2 s: se ha
 * cerrado y la consola está en el inicio), se abre LauncherMount otra vez. Si en su
 * lugar aparece otra app, se deja. Solo cuenta si la app ha estado abierta al
 * menos MIN_RUN s: muchas apps homebrew (Payload Manager, iconos de payloads)
 * arrancan, cargan su payload y se cierran solas; volver entonces a LauncherMount
 * cortaba su apertura. */
#define MIN_RUN 10
#define WEB_MIN_RUN 3
static int  watch_app = 0;      /* 0 = nada que vigilar, -1 = esperando a que arranque */
static char watch_tid[16];      /* 0.65: lo lanzado; un juego (PPSA/CUSA) vuelve aunque dure poco */
static long watch_since = 0;    /* cuándo se lanzó; luego, cuándo apareció como bigapp */
static int  watch_gone = 0;     /* comprobaciones seguidas sin bigapp */

static void watch_start(void) {
  struct stat st;
  if (!stat(NORETURN, &st)) return;
  watch_app = -1;
  watch_since = (long)time(NULL);
}

/* Diagnóstico: cada cambio de la bigapp, con la hora, en /data/launchermount/agent.log
 * (máx. ~64 KB). Sirve para ver qué hace el navegador al cerrarlo con ○. */
#define AGENT_LOG "/data/launchermount/agent.log"
static void log_bigapp(const char *what) {
  static int last = -2;
  int cur = sceSystemServiceGetAppIdOfRunningBigApp();
  struct stat st;
  FILE *f;
  if (!what && cur == last) return;
  last = cur;
  if (!stat(AGENT_LOG, &st) && st.st_size > 64 * 1024) unlink(AGENT_LOG);
  if (!(f = fopen(AGENT_LOG, "a"))) return;
  fprintf(f, "%ld bigapp=0x%x watch=0x%x %s\n", (long)time(NULL), cur, watch_app, what ? what : "");
  fclose(f);
}

/* El navegador no es una bigapp (sigue a -1 mientras está abierto), así que
 * para las apps web se vigilan sus procesos: los que aparecen en los primeros
 * segundos tras abrirlo y no estaban antes. Cuando no queda ninguno, se ha
 * cerrado. */
#define NAMES 96
typedef char pname_t[20];
static pname_t web_base[NAMES], web_new[NAMES];
static int web_nbase = 0, web_nnew = 0;
static int web_watch = 0;       /* 1 = vigilando el navegador */
static long web_since = 0;
static int web_gone = 0;

static int proc_names(pname_t *out, int max) {
  int mib[4] = { 1, 14, 8, 0 }, n = 0;
  size_t size;
  uint8_t *buf;
  if (sysctl(mib, 4, 0, &size, 0, 0) || !(buf = malloc(size))) return 0;
  if (sysctl(mib, 4, buf, &size, 0, 0)) { free(buf); return 0; }
  for (uint8_t *p = buf; p < buf + size && n < max;) {
    int len = *(int *)p, dup = 0;
    const char *nm = (char *)&p[447];
    for (int i = 0; i < n; i++) if (!strncmp(out[i], nm, sizeof(pname_t) - 1)) { dup = 1; break; }
    if (!dup && nm[0]) { strncpy(out[n], nm, sizeof(pname_t) - 1); out[n][sizeof(pname_t) - 1] = 0; n++; }
    if (len <= 0) break;
    p += len;
  }
  free(buf);
  return n;
}

static int has_name(pname_t *set, int n, const char *nm) {
  for (int i = 0; i < n; i++) if (!strcmp(set[i], nm)) return 1;
  return 0;
}

static void log_line(const char *msg) {
  FILE *f = fopen(AGENT_LOG, "a");
  if (!f) return;
  fprintf(f, "%ld %s\n", (long)time(NULL), msg);
  fclose(f);
}

static void check_web(void) {
  pname_t now_names[NAMES];
  long now = (long)time(NULL);
  int n, alive = 0;
  char msg[160];
  if (!web_watch) return;
  if (sceSystemServiceGetAppIdOfRunningBigApp() > 0) { web_watch = 0; log_line("web: hay otra app, no se vuelve"); return; }
  n = proc_names(now_names, NAMES);
  if (now - web_since <= 6) {                   /* aprender los procesos del navegador */
    for (int i = 0; i < n; i++)
      if (!has_name(web_base, web_nbase, now_names[i]) && !has_name(web_new, web_nnew, now_names[i]) && web_nnew < NAMES) {
        strcpy(web_new[web_nnew++], now_names[i]);
        snprintf(msg, sizeof(msg), "web: proceso nuevo %s", now_names[i]);
        log_line(msg);
      }
    return;
  }
  if (!web_nnew) { web_watch = 0; log_line("web: sin procesos nuevos, no se vigila"); return; }
  for (int i = 0; i < web_nnew; i++) if (has_name(now_names, n, web_new[i])) { alive = 1; break; }
  if (alive) { web_gone = 0; return; }
  if (++web_gone < 2) return;
  web_watch = 0;
  /* el navegador solo se cierra con ○: aquí no hay apps que salgan solas, basta
   * descartar un fallo al abrir (antes MIN_RUN = 10 s y no volvía si se cerraba rápido) */
  if (now - web_since < WEB_MIN_RUN) { log_line("web: cerrada antes de WEB_MIN_RUN"); return; }
  log_line("web: navegador cerrado, vuelta a LauncherMount");
  if (open_lm()) notify("LauncherMount: no se pudo volver (¿websrv cargado?)");
}

static void check_return(void) {
  int cur;
  long now = (long)time(NULL);
  if (!watch_app) return;
  cur = sceSystemServiceGetAppIdOfRunningBigApp();
  if (watch_app < 0) {                          /* esperando a que el juego arranque */
    if (cur > 0 && cur != killed_app) { watch_app = cur; watch_gone = 0; watch_since = now; }
    else if (now - watch_since > 90) watch_app = 0;
    return;
  }
  if (cur == watch_app) { watch_gone = 0; return; }
  if (cur > 0) { watch_app = 0; return; }       /* ahora hay otra app: no se toca */
  if (++watch_gone < 2) return;
  {
    int old = watch_app;
    watch_app = 0;
    if (now - watch_since < MIN_RUN && strncmp(watch_tid, "PPSA", 4) && strncmp(watch_tid, "CUSA", 4)) {
      log_bigapp("cerrada antes de MIN_RUN"); return;
    }
    /* 0.63: el juego aún se está cerrando (su proceso sigue): lanzar ya da 0x80020010
     * y la PS5 enseña un error. Se espera a que desaparezca (máx. 8 s). */
    for (int i = 0; i < 80 && pid_of_app(old) > 0; i++) usleep(100 * 1000);
    usleep(300 * 1000);
  }
  log_bigapp("vuelta a LauncherMount");
  if (open_lm()) notify("LauncherMount: no se pudo volver (¿websrv cargado?)");
}

/* Icono "LauncherMount" del inicio (app web registrada por el instalador): su
 * deeplinkUri es http://127.0.0.1:9095/open. El navegador pide esa URL; se le
 * contesta y se abre LauncherMount (cerrando antes la bigapp, como check_door). */
#define TILE_PORT 9095
static int tile_fd = -1;

static void tile_listen(void) {
  struct sockaddr_in sa;
  int one = 1;
  if ((tile_fd = socket(AF_INET, SOCK_STREAM, 0)) < 0) return;
  setsockopt(tile_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  memset(&sa, 0, sizeof(sa));
  sa.sin_family = AF_INET;
  sa.sin_port = htons(TILE_PORT);
  sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(tile_fd, (struct sockaddr *)&sa, sizeof(sa)) || listen(tile_fd, 4)) {
    close(tile_fd); tile_fd = -1; return;
  }
  fcntl(tile_fd, F_SETFL, O_NONBLOCK);
}

/* Procesos que existían hace unos segundos: al llegar la petición del icono,
 * los nuevos son los del navegador que el menú acaba de abrir. */
#define PIDS 512
#define SNAPS 10
int sceKernelGetAppInfo(pid_t pid, void *info);
int sceSystemServiceGetAppTitleId(int app_id, char *title_id);
int sceLncUtilSetAppFocus(int app_id, int flags);


/* La bigapp es LauncherMount: la abierta por el icono, o FAKE00000 (websrv). */
static int is_lm(int app) {
  char tid[16] = { 0 }, msg[80];
  int rc;
  if (app <= 0) return 0;
  if (app == lm_app || app == host_app) return 1;
  rc = sceSystemServiceGetAppTitleId(app, tid);
  snprintf(msg, sizeof(msg), "tile: bigapp 0x%x titulo rc=0x%x '%.9s'", app, rc, tid);
  log_line(msg);
  return !rc && (!strncmp(tid, "FAKE00000", 9) || !strncmp(tid, TILE_TID, 9));
}
static pid_t snap[SNAPS][PIDS];
static int snap_n[SNAPS], snap_head = 0, snap_count = 0;

static int list_pids(pid_t *out, int max) {
  int mib[4] = { 1, 14, 8, 0 }, n = 0;
  size_t size;
  uint8_t *buf;
  if (sysctl(mib, 4, 0, &size, 0, 0) || !(buf = malloc(size))) return 0;
  if (!sysctl(mib, 4, buf, &size, 0, 0))
    for (uint8_t *p = buf; p < buf + size && n < max;) {
      int len = *(int *)p;
      out[n++] = *(pid_t *)&p[72];
      if (len <= 0) break;
      p += len;
    }
  free(buf);
  return n;
}

static void snap_pids(void) {                    /* una vez por segundo */
  snap_n[snap_head] = list_pids(snap[snap_head], PIDS);
  snap_head = (snap_head + 1) % SNAPS;
  if (snap_count < SNAPS) snap_count++;
}

/* App ids de sistema (NPXS…) de los procesos nuevos: el navegador. */
static int browser_apps(int *ids, int max) {
  pid_t now[PIDS];
  int n = list_pids(now, PIDS), k = 0;
  int old = snap_count < SNAPS ? 0 : snap_head;  /* la foto más antigua */
  char msg[96];
  if (!snap_count) return 0;
  for (int i = 0; i < n && k < max; i++) {
    struct { uint32_t app_id; uint32_t pad; uint64_t unk; char title_id[16]; char rest[0x80]; } ai;
    int seen = 0, dup = 0;
    for (int j = 0; j < snap_n[old]; j++) if (snap[old][j] == now[i]) { seen = 1; break; }
    if (seen) continue;
    memset(&ai, 0, sizeof(ai));
    if (sceKernelGetAppInfo(now[i], &ai) || !ai.app_id || strncmp(ai.title_id, "NPXS", 4)) continue;
    for (int j = 0; j < k; j++) if (ids[j] == (int)ai.app_id) dup = 1;
    if (dup) continue;
    ids[k++] = (int)ai.app_id;
    snprintf(msg, sizeof(msg), "tile: navegador %.9s app 0x%x (pid %d)", ai.title_id, ai.app_id, now[i]);
    log_line(msg);
  }
  return k;
}

static void check_tile(void) {
  static const char ok[] = "HTTP/1.0 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
    "Cache-Control: no-store\r\nConnection: close\r\n\r\n"
    "<html><body style='background:#05060d;color:#8fb8ff;font:28px sans-serif;margin:0;"
    "display:flex;align-items:center;justify-content:center;height:100vh'>"
    "<p>LauncherMount está abierto. Pulsa ○ para cerrar esta ventana.</p></body></html>";
  static const char nf[] = "HTTP/1.0 404 Not Found\r\nConnection: close\r\n\r\n";
  static time_t last = 0;
  char req[256] = { 0 };
  int c, open_it, ids[8], nids, app;
  if (tile_fd < 0 || (c = accept(tile_fd, NULL, NULL)) < 0) return;
  for (int i = 0; i < 20 && read(c, req, sizeof(req) - 1) < 0; i++) usleep(10 * 1000);
  open_it = !strncmp(req, "GET /open", 9);
  write(c, open_it ? ok : nf, strlen(open_it ? ok : nf));
  close(c);
  if (!open_it || time(NULL) - last < 5) return;   /* recargas del navegador */
  last = time(NULL);
  nids = browser_apps(ids, 8);
  log_line("tile: abrir LauncherMount");
  watch_app = 0; web_watch = 0;
  /* El navegador NO se cierra a la fuerza: con sceSystemServiceKillApp la PS5
   * lo vuelve a abrir (o cierra la app que ocupa su hueco) 20-35 s después, y
   * eso cerraba LauncherMount (logs 0.25 y 0.29). LauncherMount se abre encima y lo tapa; si
   * se ve al salir, se cierra con ○ (cierre normal, sin reapertura). */
  app = sceSystemServiceGetAppIdOfRunningBigApp();
  (void)nids;
  /* LauncherMount ya abierto (en la 0.25 llegó otra petición del icono 23 s después,
   * sin pulsarlo, y la reiniciaba): se le devuelve el foco sin reiniciarla. */
  if (is_lm(app)) {
    char msg[64];
    int rc = sceLncUtilSetAppFocus(app, 0);
    snprintf(msg, sizeof(msg), "tile: LauncherMount ya abierto, foco rc=0x%x", rc);
    log_line(msg);
    if (!rc) return;
  }
  kill_bigapp();
  if (open_lm()) { notify("LauncherMount: no se pudo abrir (¿websrv cargado?)"); return; }
  for (int i = 0; i < 50 && (lm_app = sceSystemServiceGetAppIdOfRunningBigApp()) <= 0; i++) usleep(100 * 1000);
  {
    char msg[48];
    snprintf(msg, sizeof(msg), "tile: LauncherMount abierto 0x%x", lm_app);
    log_line(msg);
  }
  if (!nids) log_line("tile: no se encontró el navegador");
}

/* Apps web (deeplinkUri en su param.json: Homebrew Launcher, Payload Manager...):
 * el menú las abre en el navegador; sceSystemServiceLaunchApp con su title id
 * da CE-105773-3. */
static int launch_url(const char *uri) {
  int err;
  /* 0.44: LauncherMount sigue abierto debajo: el navegador se abre encima y,
   * al cerrarlo con ○, se vuelve a LauncherMount sin pasar por el inicio. */
  web_nbase = proc_names(web_base, NAMES);       /* antes de abrir el navegador */
  web_nnew = 0;
  if ((err = sceSystemServiceLaunchWebBrowser(uri, 0))) {
    usleep(700 * 1000);
    err = sceSystemServiceLaunchWebBrowser(uri, 0);
  }
  return err ? (err < 0 ? err : -err) : 0;
}

/* Fondo del icono LauncherMount (LMNT00001, montado por kraken-mount): el
 * inicio lo lee de /user/appmeta/LMNT00001/pic0.png / pic1.png. Si faltan o son
 * distintos de los del instalador, se copian (cada 10 s, solo si hace falta). */
static void copy_if_diff(const char *src, const char *dst) {
  struct stat a, b;
  FILE *in, *out;
  char buf[65536];
  size_t n;
  if (stat(src, &a) || (!stat(dst, &b) && a.st_size == b.st_size)) return;
  if (!(in = fopen(src, "rb"))) return;
  if ((out = fopen(dst, "wb"))) {
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) fwrite(buf, 1, n, out);
    fclose(out);
    chmod(dst, 0666);
    { char m[160]; snprintf(m, sizeof(m), "fondo: copiado %s", dst); log_line(m); }
  }
  fclose(in);
}


/* ---- 0.60: biblioteca para la app nativa ----
 * La app LMNT00001 no puede leer /user/app ni /user/appmeta. El agente copia lo que
 * LauncherMount necesita de cada título (icon0.png, param.json y el fondo pic0/pic1)
 * en /data/launchermount/mirror/{appmeta,app}/... y escribe mirror/.stamp:
 *   fase 1: iconos y param.json (rápido) -> .stamp
 *   fase 2: fondos (pesados; enlace duro si se puede, si no copia) -> .stamp otra vez
 * Se rehace al arrancar, cuando la app deja mirror.req y cada 60 s si cambia la lista. */
#include <dirent.h>
#include <pthread.h>
#define MIRROR "/data/launchermount/mirror"
#define MIRROR_REQ "/data/launchermount/mirror.req"

static int mirror_tid(const char *n) {
  if (strlen(n) != 9 || !strncmp(n, "NPXS", 4)) return 0;
  for (int i = 0; i < 4; i++) if (n[i] < 'A' || n[i] > 'Z') return 0;
  for (int i = 4; i < 9; i++) if (n[i] < '0' || n[i] > '9') return 0;
  return 1;
}

static void mkdirs_m(const char *dir) {
  char tmp[512];
  snprintf(tmp, sizeof(tmp), "%s", dir);
  for (char *p = tmp + 1; *p; p++) if (*p == '/') { *p = 0; mkdir(tmp, 0777); *p = '/'; }
  mkdir(tmp, 0777);
}

/* copia si falta o cambió (tamaño u hora); big = probar antes enlace duro */
static void sync_file(const char *from, const char *to, int big) {
  struct stat a, b;
  if (stat(from, &a)) { unlink(to); return; }
  if (!stat(to, &b) && b.st_size == a.st_size && b.st_mtime >= a.st_mtime) return;
  unlink(to);
  if (big && !link(from, to)) { chmod(to, 0666); return; }
  {
    static char buf[65536];                     /* (solo el hilo del espejo copia) */
    char tmp[600];
    int in = open(from, O_RDONLY), out;
    ssize_t n;
    if (in < 0) return;
    snprintf(tmp, sizeof(tmp), "%s.tmp", to);
    if ((out = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666)) < 0) { close(in); return; }
    while ((n = read(in, buf, sizeof(buf))) > 0) if (write(out, buf, n) != n) break;
    close(in); close(out);
    chmod(tmp, 0666);
    rename(tmp, to);
  }
}

static void rm_dir_m(const char *path) {
  DIR *d = opendir(path);
  struct dirent *e;
  char sub[600];
  if (!d) { unlink(path); return; }
  while ((e = readdir(d))) {
    if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    snprintf(sub, sizeof(sub), "%s/%s", path, e->d_name);
    rm_dir_m(sub);
  }
  closedir(d);
  rmdir(path);
}

/* una pasada: src/<ID>[/sub] -> MIRROR/kind/<ID>[/sub]; devuelve cuántos títulos */
static int mirror_pass(const char *src, const char *kind, const char *sub, int pics, char *seen, size_t seen_sz) {
  DIR *d = opendir(src);
  struct dirent *e;
  int n = 0;
  if (!d) return 0;
  while ((e = readdir(d))) {
    char from[512], to[512], f1[600], f2[600];
    struct stat st;
    if (!mirror_tid(e->d_name)) continue;
    snprintf(from, sizeof(from), "%s/%s%s", src, e->d_name, sub);
    snprintf(f1, sizeof(f1), "%s/icon0.png", from);
    if (stat(f1, &st)) continue;
    snprintf(to, sizeof(to), MIRROR "/%s/%s%s", kind, e->d_name, sub);
    mkdirs_m(to);
    if (!pics) {
      snprintf(f2, sizeof(f2), "%s/icon0.png", to); sync_file(f1, f2, 0);
      snprintf(f1, sizeof(f1), "%s/param.json", from); snprintf(f2, sizeof(f2), "%s/param.json", to); sync_file(f1, f2, 0);
      if (seen && strlen(seen) + 12 < seen_sz) { strcat(seen, e->d_name); strcat(seen, ";"); }
    } else {
      snprintf(f1, sizeof(f1), "%s/pic0.png", from); snprintf(f2, sizeof(f2), "%s/pic0.png", to); sync_file(f1, f2, 1);
      snprintf(f1, sizeof(f1), "%s/pic1.png", from); snprintf(f2, sizeof(f2), "%s/pic1.png", to); sync_file(f1, f2, 1);
      /* 0.87: títulos que solo traen el fondo en .dds */
      {
        struct stat p0, p1;
        char g0[600], g1[600];
        snprintf(g0, sizeof(g0), "%s/pic0.png", from); snprintf(g1, sizeof(g1), "%s/pic1.png", from);
        if (stat(g0, &p0) && stat(g1, &p1)) {
          snprintf(f1, sizeof(f1), "%s/pic0.dds", from); snprintf(f2, sizeof(f2), "%s/pic0.dds", to); sync_file(f1, f2, 1);
          if (stat(f1, &p0)) { snprintf(f1, sizeof(f1), "%s/pic1.dds", from); snprintf(f2, sizeof(f2), "%s/pic1.dds", to); sync_file(f1, f2, 1); }
        }
      }
      /* 0.86: música del juego (la app la suena al ponerse encima) */
      snprintf(f1, sizeof(f1), "%s/snd0.at9", from); snprintf(f2, sizeof(f2), "%s/snd0.at9", to); sync_file(f1, f2, 1);
    }
    n++;
  }
  closedir(d);
  return n;
}

/* quita del espejo lo que ya no está instalado */
static void mirror_prune(const char *kind, const char *seen) {
  char dir[256], key[16];
  DIR *d;
  struct dirent *e;
  snprintf(dir, sizeof(dir), MIRROR "/%s", kind);
  if (!(d = opendir(dir))) return;
  while ((e = readdir(d))) {
    if (!mirror_tid(e->d_name)) continue;
    snprintf(key, sizeof(key), "%s;", e->d_name);
    if (!strstr(seen, key)) { char p[600]; snprintf(p, sizeof(p), "%s/%s", dir, e->d_name); rm_dir_m(p); }
  }
  closedir(d);
}

/* 0.68: la app no puede listar carpetas de /data: el agente escribe la lista de
 * las carpetas de personalización en MIRROR/ls/<ruta con '/' -> '_'>.txt */
static void mirror_ls(const char *dir) {
  char out[300], tmp[310], *o;
  DIR *d;
  struct dirent *e;
  FILE *f;
  mkdirs_m(dir);
  mkdirs_m(MIRROR "/ls");
  o = out + snprintf(out, sizeof(out), MIRROR "/ls/");
  for (const char *p = dir; *p && o < out + sizeof(out) - 8; p++) *o++ = *p == '/' ? '_' : *p;
  snprintf(o, out + sizeof(out) - o, ".txt");
  snprintf(tmp, sizeof(tmp), "%s.tmp", out);
  if (!(d = opendir(dir))) return;
  if ((f = fopen(tmp, "w"))) {
    while ((e = readdir(d))) if (e->d_name[0] != '.') fprintf(f, "%s\n", e->d_name);
    fclose(f);
    rename(tmp, out);
  }
  closedir(d);
}

static void mirror_stamp(int phase) {
  FILE *f = fopen(MIRROR "/.stamp.tmp", "w");
  if (f) { fprintf(f, "%ld %d\n", (long)time(NULL), phase); fclose(f); rename(MIRROR "/.stamp.tmp", MIRROR "/.stamp"); }
}

static volatile int mirror_busy;
static char mirror_last[8192];

static void *mirror_thread(void *arg) {
  static char seen_m[8192], seen_a[8192];
  int n;
  log_line("espejo: empieza");
  char msg[64];
  (void)arg;
  seen_m[0] = seen_a[0] = 0;
  mkdirs_m(MIRROR "/appmeta");
  mkdirs_m(MIRROR "/app");
  n = mirror_pass("/user/appmeta", "appmeta", "", 0, seen_m, sizeof(seen_m));
  n += mirror_pass("/user/app", "app", "/sce_sys", 0, seen_a, sizeof(seen_a));
  mirror_prune("appmeta", seen_m);
  mirror_prune("app", seen_a);
  {                                   /* 0.63: la app no puede listar carpetas: índice */
    FILE *f = fopen(MIRROR "/list.tmp", "w");
    if (f) { fprintf(f, "%s\n%s\n", seen_m, seen_a); fclose(f); rename(MIRROR "/list.tmp", MIRROR "/list.txt"); }
  }
  mirror_ls("/data/launchermount/wallpapers");
  mirror_ls("/data/launchermount/music");
  mirror_ls("/data/launchermount/fonts");
  mirror_ls("/data/launchermount/sounds");
  mirror_ls("/data/launchermount/info");                /* 0.72: info de los juegos (crea la carpeta) */
  mirror_stamp(1);
  mirror_pass("/user/appmeta", "appmeta", "", 1, NULL, 0);
  mirror_pass("/user/app", "app", "/sce_sys", 1, NULL, 0);
  mirror_stamp(2);
  snprintf(mirror_last, sizeof(mirror_last), "%s|%s", seen_m, seen_a);
  snprintf(msg, sizeof(msg), "espejo: %d titulos", n);
  log_line(msg);
  mirror_busy = 0;
  return NULL;
}

static void mirror_start(void) {
  pthread_t th;
  if (mirror_busy) return;
  mirror_busy = 1;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setstacksize(&at, 1024 * 1024);
  if (pthread_create(&th, &at, mirror_thread, NULL)) { mirror_busy = 0; return; }
  pthread_detach(th);
}

/* cada 100 ms: petición de la app; cada 60 s: ¿cambió la lista de títulos? */
static void check_mirror(int tick) {
  struct stat st;
  if (!stat(MIRROR_REQ, &st)) { unlink(MIRROR_REQ); mirror_start(); return; }
  if (tick % 600 == 0) {
    char now[8192] = { 0 }, a[4096] = { 0 };
    DIR *d;
    struct dirent *e;
    if ((d = opendir("/user/appmeta"))) {
      while ((e = readdir(d))) if (mirror_tid(e->d_name) && strlen(now) + 12 < sizeof(now) / 2) { strcat(now, e->d_name); strcat(now, ";"); }
      closedir(d);
    }
    (void)a;
    if (!strstr(mirror_last, now) || !mirror_last[0]) mirror_start();
  }
}

static void check_background(void) {
  /* 0.67: el fondo viaja en el propio ffpkg (sce_sys); el inicio lo lee de appmeta */
  static const char *f[] = { "pic0.png", "pic1.png", "pic0.dds" };
  struct stat st;
  char src[128], dst[128];
  if (stat("/user/appmeta/" TILE_TID, &st) || stat("/system_ex/app/" TILE_TID "/sce_sys", &st)) return;
  for (int i = 0; i < 3; i++) {
    snprintf(src, sizeof(src), "/system_ex/app/" TILE_TID "/sce_sys/%s", f[i]);
    snprintf(dst, sizeof(dst), "/user/appmeta/" TILE_TID "/%s", f[i]);
    copy_if_diff(src, dst);
  }
}

int main(void) {
  pid_t pid;

  syscall(SYS_thr_set_name, -1, NAME);
  while ((pid = find_other(NAME)) > 0) { kill(pid, SIGKILL); sleep(1); }
  /* 0.49: el agente se llamaba aurora-agent.elf; si sigue vivo ocupa el 9095 */
  while ((pid = find_other("aurora-agent.elf")) > 0) { kill(pid, SIGKILL); sleep(1); }

  if (sceUserServiceInitialize(0)) return 1;
  kernel_set_ucred_authid(-1, 0x4801000000000013L);
  mkdir("/data/launchermount", 0755);

  /* mensajes de lmldr.c / elfldr.c / pt.c (puts, perror) a un fichero */
  if (freopen("/data/launchermount/lmldr.log", "a", stdout)) {
    setvbuf(stdout, NULL, _IONBF, 0);
    dup2(fileno(stdout), 2);
    printf("--- agente %ld\n", (long)time(NULL));
  }
  tile_listen();
  mirror_start();                               /* 0.60: biblioteca para la app nativa */
  {                                             /* 0.63: qué sabe hacer este agente (la app lo mira) */
    FILE *pf = fopen("/data/launchermount/agent.proto", "w");
    if (pf) { fputs("11\n", pf); fclose(pf); }
  }
  notify("LauncherMount Agent activo");
  autostart();

  for (;;) {
    char id[512] = { 0 };
    FILE *f = fopen(REQUEST, "r");
    if (f) {
      char from[64] = { 0 };
      if (fgets(id, sizeof(id), f)) id[strcspn(id, "\r\n")] = 0;
      if (fgets(from, sizeof(from), f) && !strncmp(from, "from=", 5)) {
        from[strcspn(from, "\r\n")] = 0;
        if (strlen(from + 5) == 9) snprintf(return_tid, sizeof(return_tid), "%s", from + 5);
      }
      fclose(f);
      unlink(REQUEST);
      log_bigapp(id);
      if (!strcmp(id, "EXIT")) {
        /* salir de LauncherMount: cerrar la app en primer plano devuelve al inicio */
        int app_id;
        usleep(300 * 1000);
        if ((app_id = sceSystemServiceGetAppIdOfRunningBigApp()) > 0)
          sceSystemServiceKillApp(app_id, -1, 0, 0);
      } else if (!strncmp(id, "URL ", 4)) {
        int err = launch_url(id + 4);
        if (err) {
          char msg[96];
          snprintf(msg, sizeof(msg), "LauncherMount: no se pudo abrir la app web (0x%08x)", (unsigned)err);
          notify(msg);
        } else if (stat(NORETURN, &(struct stat){0})) {
          web_watch = 1; web_gone = 0; web_since = (long)time(NULL);
        }
      } else if (strlen(id) == 9) {
        /* LauncherMount ya hizo el efecto de apagado: se lanza sin esperar */
        int err;
        snprintf(watch_tid, sizeof(watch_tid), "%s", id);
        err = launch_title(id);
        if (err < 0) {
          char msg[96];
          snprintf(msg, sizeof(msg), "LauncherMount: no se pudo abrir %s (0x%08x)", id, (unsigned)err);
          notify(msg);
        } else watch_start();
      }
    }
    {
      static int tick = 0;
      log_bigapp(NULL);
      check_return();                           /* cada 100 ms: volver cuanto antes */
      if (tick % 5 == 0) check_web();         /* cada 0,5 s (lista de procesos) */
      check_tile();                             /* icono del inicio */
      check_mirror(tick);
      check_host();                             /* LMNT00001 → cargar LauncherMount */
      if (tick % 10 == 0) snap_pids();
      if (tick % 100 == 0) check_background();
      if (++tick % 10 == 0) check_door();     /* una vez por segundo */
    }
    usleep(100 * 1000);
  }
  return 0;
}
