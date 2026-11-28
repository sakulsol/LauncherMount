/* LauncherMount Setup - payload que envía el icono del PKG (tile/) al ELF loader.
 *
 * Lleva dentro (setup/blob.bin, generado por pack.py) todos los archivos de
 * LauncherMount. Al ejecutarse:
 *   1. si /data/homebrew/LauncherMount/VERSION no coincide con la suya, los copia:
 *      la interfaz a /data/homebrew/LauncherMount y el agente a la carpeta de
 *      autoarranque de Payload Manager;
 *   2. si el agente no está en marcha, lo envía al ELF loader;
 *   3. registra el icono "LauncherMount" del inicio (app web LMNT00001 cuyo
 *      deeplink lo atiende el agente en 127.0.0.1:9095; método del tile de
 *      kraken-mount / ShadowMountPlus: sce_sys en /user/app + InstallTitleDir);
 *   4. cierra la bigapp y abre LauncherMount con websrv.
 * GPL-3.0-or-later.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <dirent.h>
#include <sys/sysctl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include <ps5/kernel.h>

#define LM_DIR  "/data/homebrew/LauncherMount"
#define AGENT_DIR   "/data/pldmgr/payloads/local/launchermount-agent"
#define AGENT_NAME  "lm-agent.elf"
#define HBLDR_LM "/hbldr?pipe=0&daemon=0&path=" LM_DIR "/launchermount.elf" \
                     "&cwd=" LM_DIR "&env=TMPDIR%3D/user/temp"

__asm__(".section .rodata\n.balign 16\n.global lm_blob\nlm_blob:\n.incbin \"" BLOB "\"\n"
        ".global lm_blob_end\nlm_blob_end:\n.previous\n");
extern const uint8_t lm_blob[], lm_blob_end[];

int  sceSystemServiceGetAppIdOfRunningBigApp(void);
int  sceSystemServiceKillApp(int app_id, int how, int reason, int core_dump);
int  sceKernelSendNotificationRequest(int, void *, size_t, int);
int  sceUserServiceInitialize(void *);
int  sceAppInstUtilInitialize(void);
int  sceAppInstUtilAppInstallAll(void *);

#define TILE_ID   "LMNT00001"
#define TILE_APP  "/user/app/" TILE_ID
#define TILE_OK   "/data/launchermount/tile.ok"
#define APP_DB    "/system_data/priv/mms/app.db"

static void notify(const char *msg) {
  struct { char pad[0x2d]; char message[3075]; } n;
  memset(&n, 0, sizeof(n));
  snprintf(n.message, sizeof(n.message), "%s", msg);
  sceKernelSendNotificationRequest(0, &n, sizeof(n), 0);
}

static int tcp_local(int port) {
  struct sockaddr_in sa;
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return -1;
  memset(&sa, 0, sizeof(sa));
  sa.sin_family = AF_INET;
  sa.sin_port = htons(port);
  sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (connect(fd, (struct sockaddr *)&sa, sizeof(sa))) { close(fd); return -1; }
  return fd;
}

static int http_local(const char *path) {
  char req[600], resp[64] = { 0 };
  int code = -1, fd = tcp_local(8080);
  if (fd < 0) return -1;
  snprintf(req, sizeof(req), "GET %s HTTP/1.0\r\nHost: 127.0.0.1\r\n\r\n", path);
  if (write(fd, req, strlen(req)) > 0 && read(fd, resp, sizeof(resp) - 1) > 12) code = atoi(resp + 9);
  close(fd);
  return code;
}

static int running(const char *name) {
  int mib[4] = { 1, 14, 8, 0 }, found = 0;
  size_t size;
  uint8_t *buf;
  if (sysctl(mib, 4, 0, &size, 0, 0) || !(buf = malloc(size))) return 0;
  if (!sysctl(mib, 4, buf, &size, 0, 0))
    for (uint8_t *p = buf; p < buf + size;) {
      int len = *(int *)p;
      if (!strcmp((char *)&p[447], name) && *(pid_t *)&p[72] != getpid()) found = 1;
      if (len <= 0) break;
      p += len;
    }
  free(buf);
  return found;
}

/* blob: "LMB1", luego entradas [u8 tipo][u16 len ruta][u32 tamaño][ruta][datos]
 * tipo 0 = archivo, 1 = carpeta; las rutas son absolutas en la consola. */
typedef struct { const char *path; const uint8_t *data; uint32_t size; int dir; } entry_t;

static const uint8_t *next(const uint8_t *p, entry_t *e, char *path) {
  uint16_t pl;
  if (p + 7 > lm_blob_end) return NULL;
  e->dir = p[0];
  memcpy(&pl, p + 1, 2);
  memcpy(&e->size, p + 3, 4);
  p += 7;
  if (pl >= 512 || p + pl + e->size > lm_blob_end) return NULL;
  memcpy(path, p, pl);
  path[pl] = 0;
  e->path = path;
  e->data = p + pl;
  return p + pl + e->size;
}

static int mkdirs(const char *dir) {
  char tmp[512];
  snprintf(tmp, sizeof(tmp), "%s", dir);
  for (char *s = tmp + 1; *s; s++)
    if (*s == '/') { *s = 0; mkdir(tmp, 0777); *s = '/'; }
  return mkdir(tmp, 0777) && errno != EEXIST ? -1 : 0;
}

static int write_file(const char *path, const uint8_t *data, uint32_t size) {
  char tmp[520];
  int fd;
  snprintf(tmp, sizeof(tmp), "%s.new", path);
  if ((fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0777)) < 0) return -1;
  for (uint32_t off = 0; off < size;) {
    ssize_t w = write(fd, data + off, size - off);
    if (w <= 0) { close(fd); unlink(tmp); return -1; }
    off += (uint32_t)w;
  }
  close(fd);
  return rename(tmp, path);
}

/* Contenido de una entrada del blob por su ruta, o NULL. */
static const uint8_t *find(const char *want, uint32_t *size) {
  char path[512];
  entry_t e;
  for (const uint8_t *p = lm_blob + 4; p && p < lm_blob_end;) {
    if (!(p = next(p, &e, path))) break;
    if (!e.dir && !strcmp(path, want)) { *size = e.size; return e.data; }
  }
  return NULL;
}

static int install(void) {
  char path[512];
  entry_t e;
  int n = 0;
  for (const uint8_t *p = lm_blob + 4; p && p < lm_blob_end;) {
    if (!(p = next(p, &e, path))) break;
    if (e.dir) { if (mkdirs(path)) return -1; continue; }
    char *slash = strrchr(path, '/');
    *slash = 0; mkdirs(path); *slash = '/';
    if (write_file(path, e.data, e.size)) return -1;
    n++;
  }
  return n;
}


/* 0.49: Aurora pasa a llamarse LauncherMount también en la consola.
 * Se mueven los datos del usuario (tema, ajustes, favoritos, fondos, música,
 * carátulas…) y se quita el agente viejo para que no arranque dos veces. */
#define OLD_DATA   "/data/aurora"
#define OLD_APP    "/data/homebrew/Aurora"
#define OLD_AGENT  "/data/pldmgr/payloads/local/aurora-agent"

static void rm_tree(const char *path) {
  struct stat st;
  if (lstat(path, &st)) return;
  if (S_ISDIR(st.st_mode)) {
    DIR *d = opendir(path);
    struct dirent *e;
    char sub[512];
    if (d) {
      while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(sub, sizeof(sub), "%s/%s", path, e->d_name);
        rm_tree(sub);
      }
      closedir(d);
    }
    rmdir(path);
  } else unlink(path);
}

static void migrate(void) {
  struct stat st;
  int moved = 0;
  if (!stat(OLD_DATA, &st) && stat("/data/launchermount", &st)) {
    rename(OLD_DATA, "/data/launchermount");
    moved = 1;
  }
  unlink("/data/launchermount/aurora.log");
  if (!stat(OLD_APP, &st)) { rm_tree(OLD_APP); moved = 1; }   /* la app se reinstala entera */
  if (!stat(OLD_AGENT, &st)) { rm_tree(OLD_AGENT); moved = 1; }
  if (moved) notify("LauncherMount: datos de Aurora pasados a LauncherMount");
}


/* Payload Manager: en autoload.txt el agente pasa de local/aurora-agent a
 * local/launchermount-agent; si no estaba, se añade al final. */
#define AUTOLOAD "/data/pldmgr/autoload.txt"
static void fix_autoload(void) {
  static char in[4096], orig[4096], out[4200];
  FILE *f = fopen(AUTOLOAD, "r");
  size_t n;
  int have = 0, web = 0;
  struct stat st;
  if (!f) return;                       /* sin Payload Manager: nada que tocar */
  n = fread(in, 1, sizeof(in) - 1, f);
  fclose(f);
  in[n] = 0;
  memcpy(orig, in, n + 1);
  out[0] = 0;
  for (char *line = in, *nl; line && *line; line = nl) {
    if ((nl = strchr(line, '\n'))) *nl++ = 0;
    size_t l = strlen(line);
    if (l && line[l - 1] == '\r') line[--l] = 0;
    if (!l) continue;
    if (!strcmp(line, "local/aurora-agent")) line = "local/launchermount-agent";
    if (!strcmp(line, "local/websrv")) web = 1;
    if (!strcmp(line, "local/launchermount-agent")) {
      if (have) continue;
      have = 1;
      /* la 0.51 (prueba) quitaba websrv de la lista: se repone antes del agente */
      if (!web && !stat("/data/pldmgr/payloads/local/websrv", &st)) { strcat(out, "local/websrv\n"); web = 1; }
    }
    strncat(out, line, sizeof(out) - strlen(out) - 2);
    strcat(out, "\n");
  }
  if (!have) {
    if (!web && !stat("/data/pldmgr/payloads/local/websrv", &st)) strcat(out, "local/websrv\n");
    strncat(out, "local/launchermount-agent\n", sizeof(out) - strlen(out) - 1);
  }
  if (!strcmp(orig, out)) return;
  if ((f = fopen(AUTOLOAD ".tmp", "w"))) {
    fputs(out, f);
    fclose(f);
    rename(AUTOLOAD ".tmp", AUTOLOAD);
  }
}


static int up_to_date(void) {
  uint32_t size;
  const uint8_t *v = find(LM_DIR "/VERSION", &size);
  char have[64] = { 0 };
  FILE *f = fopen(LM_DIR "/VERSION", "r");
  struct stat st;
  if (!v || !f || stat(LM_DIR "/launchermount.elf", &st) || stat(AGENT_DIR "/" AGENT_NAME, &st)) {
    if (f) fclose(f);
    return 0;
  }
  fread(have, 1, sizeof(have) - 1, f);
  fclose(f);
  return size < sizeof(have) && !memcmp(have, v, size) && strlen(have) == size;
}

static int start_agent(void) {
  uint32_t size;
  const uint8_t *elf = find(AGENT_DIR "/" AGENT_NAME, &size);
  int fd;
  if (!elf || (fd = tcp_local(9021)) < 0) return -1;
  for (uint32_t off = 0; off < size;) {
    ssize_t w = write(fd, elf + off, size - off);
    if (w <= 0) { close(fd); return -1; }
    off += (uint32_t)w;
  }
  shutdown(fd, SHUT_WR);
  close(fd);
  return 0;
}

/* sceAppInstUtil por NID (en FW 12+ no siempre se exporta por nombre; así lo
 * hace kraken-mount): Wudg3Xe3heE = AppInstallTitleDir, Sx4TTyrQccE = AppUnInstall. */
static void *appinst(const char *nid) {
  static int init = 0;
  uint32_t h = 0;
  intptr_t a;
  if (!init) { init = 1; sceUserServiceInitialize(0); sceAppInstUtilInitialize(); }
  if (kernel_dynlib_handle(-1, "libSceAppInstUtil.sprx", &h)) return NULL;
  a = kernel_dynlib_resolve(-1, h, nid);
  return a ? (void *)a : NULL;
}

/* app.db menciona el title id (búsqueda de bytes, como kraken-mount). */
static int in_app_db(void) {
  FILE *f = fopen(APP_DB, "rb");
  static char buf[1 << 16];
  size_t n, keep = 0;
  int found = 0;
  if (!f) return -1;
  while (!found && (n = fread(buf + keep, 1, sizeof(buf) - keep, f)) > 0) {
    n += keep;
    for (size_t i = 0; i + 9 <= n; i++) if (!memcmp(buf + i, TILE_ID, 9)) { found = 1; break; }
    keep = n < 8 ? n : 8;
    memmove(buf, buf + n - keep, keep);
  }
  fclose(f);
  return found;
}

__attribute__((unused)) static int register_tile(void) {
  uint32_t vs = 0, ps = 0, is = 0;
  const uint8_t *ver = find(LM_DIR "/VERSION", &vs);
  const uint8_t *param = find(LM_DIR "/tile/param.json", &ps);
  const uint8_t *icon = find(LM_DIR "/tile/icon0.png", &is);
  char have[64] = { 0 };
  struct stat st;
  FILE *f;
  int (*title_dir)(const char *, const char *, void *);
  int rc;
  if (!ver || !param || !icon) return -1;

  /* el PKG de la 0.23 (CE-100096-6) usaba el mismo title id: fuera */
  if (!stat(TILE_APP "/app.pkg", &st)) {
    int (*uninst)(const char *) = appinst("Sx4TTyrQccE");
    notify("LauncherMount: quitando el PKG anterior…");
    if (uninst) uninst(TILE_ID);
    sleep(2);
    unlink(TILE_OK);
  }
  if ((f = fopen(TILE_OK, "r"))) { fread(have, 1, sizeof(have) - 1, f); fclose(f); }
  if (strlen(have) == vs && !memcmp(have, ver, vs) && in_app_db() != 0) return 0;

  if (mkdirs(TILE_APP "/sce_sys") ||
      write_file(TILE_APP "/sce_sys/param.json", param, ps) ||
      write_file(TILE_APP "/sce_sys/icon0.png", icon, is)) return -1;
  chmod(TILE_APP "/sce_sys/param.json", 0666);
  chmod(TILE_APP "/sce_sys/icon0.png", 0666);
  /* el inicio pinta el icono desde appmeta: un icono nuevo con el título ya
   * registrado (InstallTitleDir da 0x80990002) solo se ve si se copia aquí */
  if (!mkdirs("/user/appmeta/" TILE_ID))
    write_file("/user/appmeta/" TILE_ID "/icon0.png", icon, is);

  notify("LauncherMount: creando el icono del inicio…");
  if ((title_dir = appinst("Wudg3Xe3heE")))
    rc = title_dir(TILE_ID, "/user/app/", NULL);
  else
    rc = sceAppInstUtilAppInstallAll(NULL);    /* ~20 s: registra todo /user/app */
  if (rc != 0 && (uint32_t)rc != 0x80990002u) {
    char msg[96];
    snprintf(msg, sizeof(msg), "LauncherMount: no se pudo crear el icono (0x%08x)", (unsigned)rc);
    notify(msg);
    return -1;
  }
  if ((f = fopen(TILE_OK, "w"))) { fwrite(ver, 1, vs, f); fclose(f); }
  return 0;
}

/* 0.31: el icono es la app LMNT00001 de LauncherMount.ffpkg (kraken-mount /
 * ShadowMount+). El icono web de 0.24-0.30 usaba el mismo title id: se quita
 * para que el montador pueda registrar la app. */
static void remove_web_tile(void) {
  FILE *f = fopen(TILE_APP "/sce_sys/param.json", "rb");
  char buf[4096] = { 0 };
  int (*uninst)(const char *);
  if (!f) return;
  fread(buf, 1, sizeof(buf) - 1, f);
  fclose(f);
  if (!strstr(buf, "127.0.0.1:9095")) return;       /* ya es la app del ffpkg */
  notify("LauncherMount: quitando el icono web (ahora va en LauncherMount.ffpkg)");
  if ((uninst = appinst("Sx4TTyrQccE"))) uninst(TILE_ID);
  unlink(TILE_OK);
}

/* 0.60: el "Homebrew Launcher" (FAKE00000) vuelve a ser el de websrv. La 0.59 lo
 * había vestido de LauncherMount; ya no hace falta, LauncherMount es su propia app. */
#define FAKE_APP "/user/app/FAKE00000"
#define FAKE_META "/user/appmeta/FAKE00000"
static const char FAKE_PARAM[] =
  "{\n    \"titleId\": \"FAKE00000\",\n    \"deeplinkUri\": \"http://127.0.0.1:8080\",\n"
  "    \"localizedParameters\": {\n\t\"defaultLanguage\": \"en-US\",\n\t\"en-US\": {\n"
  "\t    \"titleName\": \"Homebrew Launcher\"\n\t}\n    }\n}\n";
static void restore_fake(void) {
  char have[2048] = { 0 };
  FILE *f;
  uint32_t is = 0;
  const uint8_t *icon = find(LM_DIR "/fake-icon0.png", &is);
  int (*title_dir)(const char *, const char *, void *);
  int (*uninst)(const char *);
  if ((f = fopen(FAKE_META "/param.json", "r"))) { fread(have, 1, sizeof(have) - 1, f); fclose(f); }
  if (!strstr(have, "hbldr")) return;                 /* no es la de la 0.59: no se toca */
  if ((uninst = appinst("Sx4TTyrQccE"))) { uninst("FAKE00000"); sleep(2); }
  if (!icon || mkdirs(FAKE_APP "/sce_sys") ||
      write_file(FAKE_APP "/sce_sys/param.json", (const uint8_t *)FAKE_PARAM, sizeof(FAKE_PARAM) - 1) ||
      write_file(FAKE_APP "/sce_sys/icon0.png", icon, is)) return;
  unlink(FAKE_APP "/sce_sys/pic0.png");
  unlink(FAKE_APP "/sce_sys/pic0.dds");
  chmod(FAKE_APP "/sce_sys/param.json", 0666);
  chmod(FAKE_APP "/sce_sys/icon0.png", 0666);
  if ((title_dir = appinst("Wudg3Xe3heE"))) title_dir("FAKE00000", "/user/app/", NULL);
}

/* 0.60: abrir LauncherMount = abrir su app (LMNT00001) */
typedef struct {
  uint32_t structsize;
  uint32_t user_id;
  uint32_t app_opt;
  uint64_t crash_report;
  uint32_t check_flag;
} launch_ctx_t;
int sceUserServiceGetForegroundUser(uint32_t *user_id);
int sceUserServiceInitialize(void *);
int sceSystemServiceLaunchApp(const char *title_id, char **argv, launch_ctx_t *ctx);
static int open_native(void) {
  struct stat st;
  launch_ctx_t ctx = { 0 };
  char *argv[1] = { NULL };
  int app_id, rc;
  if (stat("/user/appmeta/LMNT00002/param.json", &st)) return -1;
  sceUserServiceInitialize(0);
  if (sceUserServiceGetForegroundUser(&ctx.user_id)) return -1;
  if ((app_id = sceSystemServiceGetAppIdOfRunningBigApp()) > 0) {
    sceSystemServiceKillApp(app_id, -1, 0, 0);
    for (int i = 0; i < 60 && sceSystemServiceGetAppIdOfRunningBigApp() == app_id; i++) usleep(50 * 1000);
    usleep(300 * 1000);
  }
  rc = sceSystemServiceLaunchApp("LMNT00002", argv, &ctx);
  return rc < 0 && (unsigned)rc != 0x80940010u ? rc : 0;
}

int main(void) {
  int app_id, fresh = 0;
  kernel_set_ucred_authid(-1, 0x4801000000000013L);
  if (memcmp(lm_blob, "LMB1", 4)) { notify("LauncherMount: instalador dañado"); return 1; }

  migrate();
  fix_autoload();
  if (!up_to_date()) {
    notify("LauncherMount: instalando…");
    if (install() < 0) { notify("LauncherMount: no se pudo instalar en /data"); return 1; }
    fresh = 1;
  }
  /* agente nuevo: se envía aunque haya uno viejo (el nuevo lo cierra al arrancar) */
  if (fresh || !running(AGENT_NAME)) {
    if (start_agent()) notify("LauncherMount: no se pudo arrancar el agente (puerto 9021)");
    else sleep(1);
  }
  mkdir("/data/launchermount", 0755);
  remove_web_tile();           /* 0.42: el icono es LauncherMount.ffpkg */
  restore_fake();
  if (!open_native()) return 0;                 /* 0.60: LauncherMount.ffpkg instalado */
  /* websrv da pantalla a LauncherMount: sin él no se puede abrir. */
  for (int i = 0; i < 10 && http_local("/version") != 200; i++) sleep(1);
  if (http_local("/version") != 200) {
    notify("LauncherMount: copia LauncherMount.ffpkg a /data/homebrew y recarga kraken-mount");
    return 1;
  }
  if ((app_id = sceSystemServiceGetAppIdOfRunningBigApp()) > 0) {   /* la app abierta */
    sceSystemServiceKillApp(app_id, -1, 0, 0);
    for (int i = 0; i < 60 && sceSystemServiceGetAppIdOfRunningBigApp() == app_id; i++) usleep(50 * 1000);
    usleep(150 * 1000);
  }
  if (http_local(HBLDR_LM) != 200) notify("LauncherMount: websrv no pudo abrirlo");
  return 0;
}
