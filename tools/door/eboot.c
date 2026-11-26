/* Aurora Door - eboot mínimo del icono "LauncherMount" del menú de la PS5.
 *
 * No hace nada por sí mismo: se pone un nombre de hilo reconocible y espera.
 * El agente de Aurora (aurora-agent.elf) lo ve, cierra esta app y abre Aurora
 * a través de websrv. Si en 60 s nadie la cierra, sale sola.
 *
 * Basado en samples/install_app/eboot.c de ps5-payload-sdk,
 * Copyright (C) 2025 John Törnblom, GPL-3.0-or-later.
 */

long
__syscall(long n, ...) {
  long a1 = 0, a2 = 0, a3 = 0, a4 = 0, a5 = 0, a6 = 0;
  __builtin_va_list ap;
  unsigned long ret;
  char iserror;

  __builtin_va_start(ap, n);
  a1 = __builtin_va_arg(ap, long);
  a2 = __builtin_va_arg(ap, long);
  a3 = __builtin_va_arg(ap, long);
  a4 = __builtin_va_arg(ap, long);
  a5 = __builtin_va_arg(ap, long);
  a6 = __builtin_va_arg(ap, long);
  __builtin_va_end(ap);

  register long r10 __asm__("r10") = a4;
  register long r8  __asm__("r8")  = a5;
  register long r9  __asm__("r9")  = a6;

  __asm__ __volatile__("syscall"
                       : "=a"(ret), "=@ccc"(iserror), "+r"(r10), "+r"(r8), "+r"(r9)
                       : "a"(n), "D"(a1), "S"(a2), "d"(a3)
                       : "rcx", "r11", "memory");

  return iserror ? -ret : ret;
}

struct timespec_ { long sec; long nsec; };

int
main(void) {
  struct timespec_ ts = { 1, 0 };
  __syscall(464, -1, "aurora-door");          /* thr_set_name: lo busca el agente */
  __syscall(0x259, 7, "aurora-door: esperando al agente\n", 0);
  for (int i = 0; i < 60; i++) __syscall(240, &ts, 0);   /* nanosleep */
  return 0;
}

void
_start(void) {
  __syscall(1, main());
  __builtin_trap();
}
