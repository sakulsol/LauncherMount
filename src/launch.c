/* Aurora Launcher - petición de lanzamiento
 *
 * La interfaz corre como "bigapp" y no puede cerrarse a sí misma y abrir otro
 * juego a la vez. Por eso deja el title id en un fichero y sale; el agente
 * (aurora-agent.elf, un payload en segundo plano) lo recoge y lanza el juego.
 */
#include "launch.h"
#include <stdio.h>
#include <sys/stat.h>
#include <errno.h>

int launch_request(const char *title_id) {
  const char *tmp = LAUNCH_REQUEST ".tmp";
  FILE *f;

  if (mkdir(AURORA_DIR, 0755) && errno != EEXIST) return -1;
  if (!(f = fopen(tmp, "w"))) return -1;
  fprintf(f, "%s\n", title_id);
  fclose(f);
  return rename(tmp, LAUNCH_REQUEST);
}
