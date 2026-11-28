
/* 0.63: si la app se cae, deja en el log la señal, la dirección y el RIP */
#include <signal.h>
#include <ucontext.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
void lm_first_trace_ref(void);
static void lm_hex(char **p, unsigned long v) {
  char t[17]; int i = 16; t[16] = 0;
  do { t[--i] = "0123456789abcdef"[v & 15]; v >>= 4; } while (v && i);
  *(*p)++ = '0'; *(*p)++ = 'x';
  while (t[i]) *(*p)++ = t[i++];
}
static void lm_crash(int sig, siginfo_t *si, void *uc) {
  char b[256], *p = b;
  const char *h = "CAIDA sig=";
  mcontext_t *m = &((ucontext_t *)uc)->uc_mcontext;
  while (*h) *p++ = *h++;
  lm_hex(&p, (unsigned long)sig);
  h = " addr="; while (*h) *p++ = *h++; lm_hex(&p, (unsigned long)si->si_addr);
  h = " rip="; while (*h) *p++ = *h++; lm_hex(&p, (unsigned long)m->mc_rip);
  h = " rsp="; while (*h) *p++ = *h++; lm_hex(&p, (unsigned long)m->mc_rsp);
  h = " ref="; while (*h) *p++ = *h++; lm_hex(&p, (unsigned long)(void *)lm_first_trace_ref);
  *p++ = '\n';
  int fd = open("/data/launchermount/launchermount.log", O_WRONLY | O_CREAT | O_APPEND, 0666);
  if (fd >= 0) { write(fd, b, p - b); close(fd); }
  signal(sig, SIG_DFL);
  raise(sig);
}
__attribute__((constructor(102))) static void lm_crash_handler(void) {
  struct sigaction sa;
  memset(&sa, 0, sizeof(sa));
  sa.sa_sigaction = lm_crash;
  sa.sa_flags = SA_SIGINFO;
  sigaction(SIGSEGV, &sa, NULL); sigaction(SIGBUS, &sa, NULL);
  sigaction(SIGILL, &sa, NULL);  sigaction(SIGFPE, &sa, NULL);
  sigaction(SIGABRT, &sa, NULL);
}
