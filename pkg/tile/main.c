/* LauncherMount: icono de la pantalla de inicio (LMNT00001, eboot nativo fSELF
 * dentro de LauncherMount.ffpkg, montado por kraken-mount o ShadowMount+).
 * 1. Pide al agente que abra LauncherMount (GET /open en 127.0.0.1:9095): el
 *    agente cierra esta app y abre LauncherMount con websrv. Sin navegador.
 * 2. Si el agente no responde, envía el instalador (assets/lm-setup.dat, un
 *    payload) al cargador de ELF (127.0.0.1:9021): instala o actualiza
 *    LauncherMount y el agente, y lo abre.
 * GPL-3.0-or-later. */
#include <stdint.h>
#include <stddef.h>
#include <string.h>

typedef unsigned int socklen_t;
struct sockaddr_in { uint8_t sin_len, sin_family; uint16_t sin_port; uint32_t sin_addr; char zero[8]; };

int open(const char *path, int flags, ...);
long read(int fd, void *buf, size_t n);
long write(int fd, const void *buf, size_t n);
int close(int fd);
int socket(int domain, int type, int proto);
int connect(int fd, const void *addr, socklen_t len);
int shutdown(int fd, int how);
int sceKernelUsleep(unsigned int us);
int sceKernelSendNotificationRequest(int, void *, size_t, int);
int sceSystemServiceLoadExec(const char *path, const char **argv);

/* El payload va con 16 bytes delante ("LMSETUP1" + ceros) para que el
 * empaquetador no lo tome por un módulo y lo firme. */
#define SETUP "/app0/assets/lm-setup.dat"
#define SETUP_SKIP 16

static void notify(const char *text) {
  struct { char pad[0x2d]; char message[0x3ff]; } req;
  memset(&req, 0, sizeof(req));
  strncpy(req.message, text, sizeof(req.message) - 1);
  sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}

static int send_setup(void) {
  static char buf[1 << 20];
  struct sockaddr_in sa;
  int fd, s;
  long n;
  if ((fd = open(SETUP, 0)) < 0) return -1;
  if (read(fd, buf, SETUP_SKIP) != SETUP_SKIP || memcmp(buf, "LMSETUP1", 8)) { close(fd); return -1; }
  if ((s = socket(2, 1, 0)) < 0) { close(fd); return -2; }
  memset(&sa, 0, sizeof(sa));
  sa.sin_len = sizeof(sa);
  sa.sin_family = 2;
  sa.sin_port = (uint16_t)((9021 >> 8) | ((9021 & 0xff) << 8));
  sa.sin_addr = 0x0100007f;                      /* 127.0.0.1 */
  if (connect(s, &sa, sizeof(sa)) < 0) { close(s); close(fd); return -3; }
  while ((n = read(fd, buf, sizeof(buf))) > 0)
    for (long off = 0; off < n;) {
      long w = write(s, buf + off, (size_t)(n - off));
      if (w <= 0) { close(s); close(fd); return -4; }
      off += w;
    }
  shutdown(s, 1);
  close(s);
  close(fd);
  return n < 0 ? -5 : 0;
}

/* GET /open al agente; 0 si contestó. */
static int ask_agent(void) {
  static const char req[] = "GET /open HTTP/1.0\r\n\r\n";
  struct sockaddr_in sa;
  char buf[64];
  int s;
  if ((s = socket(2, 1, 0)) < 0) return -1;
  memset(&sa, 0, sizeof(sa));
  sa.sin_len = sizeof(sa);
  sa.sin_family = 2;
  sa.sin_port = (uint16_t)((9095 >> 8) | ((9095 & 0xff) << 8));
  sa.sin_addr = 0x0100007f;
  if (connect(s, &sa, sizeof(sa)) < 0) { close(s); return -1; }
  write(s, req, sizeof(req) - 1);
  read(s, buf, sizeof(buf));                     /* respuesta: el agente ya lo tiene */
  close(s);
  return 0;
}

int main(void) {
  int r;
  if (!ask_agent()) {                            /* el agente cerrará esta app */
    for (int i = 0; i < 150; i++) sceKernelUsleep(100 * 1000);
    sceSystemServiceLoadExec("exit", 0);
    for (;;) sceKernelUsleep(100 * 1000);
  }
  r = send_setup();
  if (r == -3) notify("LauncherMount: no hay cargador de ELF en el puerto 9021. Haz el jailbreak primero.");
  else if (r < 0) notify("LauncherMount: no se pudo iniciar el instalador.");
  /* El instalador abre LauncherMount y esta app se cierra sola; si no pasa
   * nada en 30 s, se sale para no dejar la pantalla de carga. */
  for (int i = 0; i < 300; i++) sceKernelUsleep(100 * 1000);
  sceSystemServiceLoadExec("exit", 0);
  for (;;) sceKernelUsleep(100 * 1000);
  return 0;
}
