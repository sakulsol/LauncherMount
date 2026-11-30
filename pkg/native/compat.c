/* LauncherMount nativo - lo que falta para correr SDL2 (ports de payload) dentro de una app.
 *
 * Descubierto con las pruebas LMTS0000x en la PS5 (fw 12.60):
 *  - libSceKeyboard y libSceImeDialog no están cargadas en una app: el driver de vídeo de
 *    SDL las llama al iniciar y en cada SDL_PollEvent -> cuelgue (CE-108255-1).
 *  - opendir/readdir/closedir y strcasestr el SDK los enlaza a libScePosixForWebKit, que
 *    una app tampoco carga (salta a la dirección 0).
 *  - SDL_RWFromFile usa la estructura FILE de FreeBSD con la libc de Sony y dice
 *    "is not a regular file or pipe": se sustituye por una versión con open/read/write.
 *  - SDL2 está compilado con libiconv, que no se necesita.
 */
#include <SDL2/SDL.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

/* --- teclado e IME: no disponibles --- */
int sceKeyboardInit(void) { return -1; }
int sceKeyboardOpen(int a, int b, int c, void *d) { (void)a; (void)b; (void)c; (void)d; return -1; }
int sceKeyboardReadState(int a, void *b) { (void)a; (void)b; return -1; }
int sceKeyboardClose(int a) { (void)a; return 0; }
int sceImeDialogGetStatus(void) { return 0; }
int sceImeDialogInit(const void *a, void *b) { (void)a; (void)b; return -1; }
int sceImeDialogGetResult(void *a) { (void)a; return -1; }
int sceImeDialogTerm(void) { return 0; }

/* --- iconv: no se usa --- */
void *libiconv_open(const char *to, const char *from) { (void)to; (void)from; return (void *)-1; }
size_t libiconv(void *cd, char **in, size_t *inl, char **out, size_t *outl) {
  (void)cd; (void)in; (void)inl; (void)out; (void)outl; errno = EINVAL; return (size_t)-1;
}
int libiconv_close(void *cd) { (void)cd; return 0; }

char *strcasestr(const char *h, const char *n) {
  size_t l = strlen(n);
  for (; *h; h++) if (!strncasecmp(h, n, l)) return (char *)h;
  return l ? NULL : (char *)h;
}

/* --- directorios ---
 * Primero getdents (libkernel). En la app nativa getdents falla en /data, así que
 * 0.68: si falla, se usa la lista que escribe el agente en
 * /data/launchermount/mirror/ls/<ruta con '/' -> '_'>.txt (un nombre por línea). */
int getdents(int fd, char *buf, int n);
void lm_trace(const char *s);
typedef struct {
  int fd, len, off, idx;           /* idx: 1 = lista del agente en buf (texto) */
  struct dirent ent;
  char buf[16384];
} lm_dir;

static int lm_index_load(lm_dir *d, const char *path) {
  char ip[600], *o;
  int fd, n;
  o = ip + snprintf(ip, sizeof(ip), "/data/launchermount/mirror/ls/");
  for (const char *p = path; *p && o < ip + sizeof(ip) - 8; p++) *o++ = *p == '/' ? '_' : *p;
  while (o > ip && o[-1] == '_') o--;               /* sin '/' final */
  snprintf(o, ip + sizeof(ip) - o, ".txt");
  if ((fd = open(ip, O_RDONLY)) < 0) return -1;
  n = read(fd, d->buf, sizeof(d->buf) - 1);
  close(fd);
  if (n < 0) return -1;
  d->buf[n] = 0;
  d->len = n; d->off = 0; d->idx = 1; d->fd = -1;
  { char m[700]; snprintf(m, sizeof(m), "carpeta por lista del agente: %s", path); lm_trace(m); }
  return 0;
}

DIR *opendir(const char *path) {
  lm_dir *d;
  int fd;
  if (!(d = calloc(1, sizeof(*d)))) return NULL;
  fd = open(path, O_RDONLY | O_DIRECTORY);
  if (fd >= 0) {
    d->fd = fd;
    d->len = getdents(fd, d->buf, sizeof(d->buf));
    if (d->len >= 0) return (DIR *)d;                 /* getdents funciona */
    close(fd);
  }
  if (lm_index_load(d, path) == 0) return (DIR *)d;
  free(d);
  return NULL;
}

struct dirent *readdir(DIR *dir) {
  lm_dir *d = (lm_dir *)dir;
  struct dirent *e;
  if (d->idx) {
    while (d->off < d->len) {
      char *s = d->buf + d->off, *nl = strchr(s, '\n');
      size_t l = nl ? (size_t)(nl - s) : strlen(s);
      d->off += (int)l + 1;
      if (l && s[l - 1] == '\r') l--;
      if (!l || l > 255) continue;
      memset(&d->ent, 0, sizeof(d->ent));
      memcpy(d->ent.d_name, s, l);
      d->ent.d_namlen = (uint8_t)l;
      d->ent.d_fileno = 1;
      d->ent.d_reclen = sizeof(d->ent);
      d->ent.d_type = DT_UNKNOWN;
      return &d->ent;
    }
    return NULL;
  }
  for (;;) {
    if (d->off >= d->len) {
      d->len = getdents(d->fd, d->buf, sizeof(d->buf));
      d->off = 0;
      if (d->len <= 0) return NULL;
    }
    e = (struct dirent *)(d->buf + d->off);
    if (!e->d_reclen) { d->len = 0; return NULL; }
    d->off += e->d_reclen;
    if (e->d_fileno) return e;
  }
}

int closedir(DIR *dir) {
  lm_dir *d = (lm_dir *)dir;
  if (!d) return -1;
  if (d->fd >= 0) close(d->fd);
  free(d);
  return 0;
}

/* --- SDL_RWFromFile con descriptores --- */
static Sint64 rw_size(SDL_RWops *c) {
  int fd = (int)(intptr_t)c->hidden.unknown.data1;
  off_t cur = lseek(fd, 0, SEEK_CUR), end = lseek(fd, 0, SEEK_END);
  lseek(fd, cur, SEEK_SET);
  return end;
}
static Sint64 rw_seek(SDL_RWops *c, Sint64 off, int whence) {
  int fd = (int)(intptr_t)c->hidden.unknown.data1;
  off_t r = lseek(fd, off, whence == RW_SEEK_SET ? SEEK_SET : whence == RW_SEEK_CUR ? SEEK_CUR : SEEK_END);
  return r < 0 ? SDL_SetError("lseek falló") : r;
}
static size_t rw_read(SDL_RWops *c, void *p, size_t size, size_t n) {
  int fd = (int)(intptr_t)c->hidden.unknown.data1;
  size_t want = size * n, got = 0;
  if (!size) return 0;
  while (got < want) {
    ssize_t r = read(fd, (char *)p + got, want - got);
    if (r <= 0) break;
    got += r;
  }
  return got / size;
}
static size_t rw_write(SDL_RWops *c, const void *p, size_t size, size_t n) {
  int fd = (int)(intptr_t)c->hidden.unknown.data1;
  size_t want = size * n, put = 0;
  if (!size) return 0;
  while (put < want) {
    ssize_t r = write(fd, (const char *)p + put, want - put);
    if (r <= 0) break;
    put += r;
  }
  return put / size;
}
static int rw_close(SDL_RWops *c) {
  if (c) { close((int)(intptr_t)c->hidden.unknown.data1); SDL_FreeRW(c); }
  return 0;
}

SDL_RWops *__wrap_SDL_RWFromFile(const char *file, const char *mode) {
  int flags, fd;
  SDL_RWops *c;
  if (!file || !mode) { SDL_SetError("SDL_RWFromFile: sin archivo"); return NULL; }
  if (strchr(mode, '+')) flags = O_RDWR | (mode[0] == 'r' ? 0 : O_CREAT) | (mode[0] == 'w' ? O_TRUNC : 0);
  else if (mode[0] == 'w') flags = O_WRONLY | O_CREAT | O_TRUNC;
  else if (mode[0] == 'a') flags = O_WRONLY | O_CREAT | O_APPEND;
  else flags = O_RDONLY;
  if (mode[0] == 'a' && strchr(mode, '+')) flags |= O_APPEND;
  if ((fd = open(file, flags, 0666)) < 0) { SDL_SetError("No se puede abrir %s", file); return NULL; }
  if (!(c = SDL_AllocRW())) { close(fd); return NULL; }
  c->size = rw_size; c->seek = rw_seek; c->read = rw_read; c->write = rw_write; c->close = rw_close;
  c->type = SDL_RWOPS_UNKNOWN;
  c->hidden.unknown.data1 = (void *)(intptr_t)fd;
  return c;
}

/* --- más huecos de la libc de Sony frente a la de FreeBSD del SDK --- */
#include <time.h>
struct tm *localtime_r(const time_t *t, struct tm *res) {
  struct tm *p = localtime(t);
  if (!p) return NULL;
  *res = *p;
  return res;
}
struct tm *gmtime_r(const time_t *t, struct tm *res) {
  struct tm *p = gmtime(t);
  if (!p) return NULL;
  *res = *p;
  return res;
}
struct dl_info;
int dladdr(const void *addr, struct dl_info *info) { (void)addr; (void)info; return 0; }
struct mmsghdr;
int recvmmsg(int s, struct mmsghdr *m, unsigned n, int f, struct timespec *t) {
  (void)s; (void)m; (void)n; (void)f; (void)t; errno = ENOSYS; return -1;
}
int sendmmsg(int s, struct mmsghdr *m, unsigned n, int f) { (void)s; (void)m; (void)n; (void)f; errno = ENOSYS; return -1; }

/* _setjmp/_longjmp (libpng): saltos directos a los de la libc, conservan la pila */
/* 0.63: setjmp/longjmp propios (diseño amd64 de FreeBSD, caben en su jmp_buf de 96 bytes).
 * El setjmp de la libc de Sony puede usar otro tamaño de búfer: FreeType (rasterizado
 * del texto) y libpng los usan con el jmp_buf de las cabeceras de FreeBSD. */
__asm__(".text\n"
        ".globl setjmp\n.globl _setjmp\nsetjmp:\n_setjmp:\n"
        "  movq (%rsp), %rdx\n"
        "  movq %rdx, 0(%rdi)\n  movq %rbx, 8(%rdi)\n  movq %rsp, 16(%rdi)\n"
        "  movq %rbp, 24(%rdi)\n  movq %r12, 32(%rdi)\n  movq %r13, 40(%rdi)\n"
        "  movq %r14, 48(%rdi)\n  movq %r15, 56(%rdi)\n"
        "  fnstcw 64(%rdi)\n  stmxcsr 68(%rdi)\n"
        "  xorl %eax, %eax\n  ret\n"
        ".globl longjmp\n.globl _longjmp\nlongjmp:\n_longjmp:\n"
        "  movl %esi, %eax\n  testl %eax, %eax\n  jnz 1f\n  incl %eax\n1:\n"
        "  movq 0(%rdi), %rdx\n  movq 8(%rdi), %rbx\n  movq 16(%rdi), %rsp\n"
        "  movq 24(%rdi), %rbp\n  movq 32(%rdi), %r12\n  movq 40(%rdi), %r13\n"
        "  movq 48(%rdi), %r14\n  movq 56(%rdi), %r15\n"
        "  fldcw 64(%rdi)\n  ldmxcsr 68(%rdi)\n"
        "  movq %rdx, (%rsp)\n  ret\n");

/* ffmpeg/openssl traen red y procesos que LauncherMount no usa (solo vídeos locales) */
#include <stdint.h>
struct addrinfo;
struct sockaddr;
struct hostent;
int fork(void) { errno = ENOSYS; return -1; }
int getaddrinfo(const char *n, const char *s, const struct addrinfo *h, struct addrinfo **r) {
  (void)n; (void)s; (void)h; if (r) *r = NULL; return 4; /* EAI_FAIL */
}
void freeaddrinfo(struct addrinfo *a) { (void)a; }
const char *gai_strerror(int e) { (void)e; return "sin red"; }
int getnameinfo(const struct sockaddr *a, unsigned l, char *h, unsigned hl, char *s, unsigned sl, int f) {
  (void)a; (void)l; (void)h; (void)hl; (void)s; (void)sl; (void)f; return 4;
}
struct hostent *gethostbyname(const char *n) { (void)n; return NULL; }
extern uint64_t sceKernelGetProcessTime(void);
void arc4random_buf(void *buf, size_t n) {
  static uint64_t x;
  if (!x) x = sceKernelGetProcessTime() | 1;
  for (size_t i = 0; i < n; i++) {
    x ^= x << 13; x ^= x >> 7; x ^= x << 17;
    ((unsigned char *)buf)[i] = (unsigned char)(x >> 24);
  }
}

/* 0.60b: funciones de proceso/terminal/memoria que el libkernel de una app no exporta
 * (la app no llegaba ni a main: un import que no existe impide cargarla). Solo las
 * piden openssl (TLS de ffmpeg), SDL_mixer (reproductores externos) y la IP en pantalla. */
#include <signal.h>
#include <sys/types.h>
struct termios;
struct ifaddrs;
struct statvfs;
int getcontext(void *u) { (void)u; errno = ENOSYS; return -1; }
int setcontext(const void *u) { (void)u; errno = ENOSYS; return -1; }
void makecontext(void *u, void (*f)(void), int argc, ...) { (void)u; (void)f; (void)argc; }
int execvp(const char *f, char *const argv[]) { (void)f; (void)argv; errno = ENOSYS; return -1; }
pid_t waitpid(pid_t p, int *st, int o) { (void)p; (void)st; (void)o; errno = ECHILD; return -1; }
int kill(pid_t p, int s) { (void)p; (void)s; errno = EPERM; return -1; }
int tcgetattr(int fd, struct termios *t) { (void)fd; (void)t; errno = ENOTTY; return -1; }
int tcsetattr(int fd, int a, const struct termios *t) { (void)fd; (void)a; (void)t; errno = ENOTTY; return -1; }
int issetugid(void) { return 0; }
int mlock(const void *a, size_t l) { (void)a; (void)l; return 0; }
int madvise(void *a, size_t l, int b) { (void)a; (void)l; (void)b; return 0; }
int socketpair(int d, int t, int p, int sv[2]) { (void)d; (void)t; (void)p; (void)sv; errno = ENOSYS; return -1; }
int sigprocmask(int h, const sigset_t *s, sigset_t *o) { (void)h; (void)s; (void)o; return 0; }
int getifaddrs(struct ifaddrs **i) { if (i) *i = NULL; errno = ENOSYS; return -1; }
void freeifaddrs(struct ifaddrs *i) { (void)i; }
int statvfs(const char *p, struct statvfs *b) { (void)p; (void)b; errno = ENOSYS; return -1; }

/* diagnóstico: primera línea posible, antes de main */
#include <stdio.h>
#include <time.h>
void lm_first_trace_ref(void) {}
__attribute__((constructor(101))) static void lm_first_trace(void) {
  if (access("/data/launchermount/debug", F_OK)) return;
  FILE *f = fopen("/data/launchermount/launchermount.log", "a");
  if (f) { fprintf(f, "%ld app nativa: cargada (antes de main)\n", (long)time(NULL)); fclose(f); }
}

/* 0.61: lo poco que queda fuera de lo que ya usaba la prueba nativa, hecho aquí */
#include <math.h>
#include <sys/stat.h>
/* 0.63: por punteros volátiles; si no, el compilador junta sinf+cosf en... sincosf
 * (este mismo) y se llama a sí mismo hasta agotar la pila. */
static float (*volatile lm_sinf)(float) = sinf, (*volatile lm_cosf)(float) = cosf;
static double (*volatile lm_sin)(double) = sin, (*volatile lm_cos)(double) = cos;
void sincosf(float x, float *s, float *c) { *s = lm_sinf(x); *c = lm_cosf(x); }
void sincos(double x, double *s, double *c) { *s = lm_sin(x); *c = lm_cos(x); }
int chdir(const char *p) { (void)p; return 0; }          /* todas las rutas son absolutas */
int access(const char *p, int mode) {
  struct stat st;
  (void)mode;
  return stat(p, &st) ? -1 : 0;
}
const char *__inet_ntop(int af, const void *src, char *dst, unsigned size) {
  const unsigned char *a = src;
  if (af != 2 || size < 16) { errno = EAFNOSUPPORT; return NULL; }
  snprintf(dst, size, "%u.%u.%u.%u", a[0], a[1], a[2], a[3]);
  return dst;
}

