/* LauncherMount - petición de lanzamiento
 *
 * La interfaz corre como "bigapp" y no puede cerrarse a sí misma y abrir otro
 * juego a la vez. Por eso deja el title id en un fichero y sale; el agente
 * (launchermount-agent.elf, un payload en segundo plano) lo recoge y lanza el juego.
 */
#include "launch.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>

int launch_request(const char *title_id) {
  const char *tmp = LAUNCH_REQUEST ".tmp";
  FILE *f;

  if (mkdir(LM_DIR, 0755) && errno != EEXIST) return -1;
  if (!(f = fopen(tmp, "w"))) return -1;
  fprintf(f, "%s\n", title_id);
#ifdef LM_NATIVE
  {                                     /* 0.63: el agente vuelve a esta app (su title id) */
    static char me[16];
    if (!me[0]) {
      FILE *p = fopen("/app0/sce_sys/param.json", "r");
      char buf[4096]; size_t n; char *t;
      if (p) {
        n = fread(buf, 1, sizeof(buf) - 1, p); buf[n] = 0; fclose(p);
        if ((t = strstr(buf, "\"titleId\"")) && (t = strchr(t + 9, '"')) && strlen(t) > 10)
          snprintf(me, sizeof(me), "%.9s", t + 1);
      }
      if (!me[0]) snprintf(me, sizeof(me), "LMNT00002");
    }
    fprintf(f, "from=%s\n", me);
  }
#endif
  fclose(f);
  return rename(tmp, LAUNCH_REQUEST);
}
