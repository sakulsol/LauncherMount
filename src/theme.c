/* Aurora Launcher - lector de temas en formato "clave = valor" */
#include "theme.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static SDL_Color rgba(Uint8 r, Uint8 g, Uint8 b, Uint8 a) {
  SDL_Color c = { r, g, b, a };
  return c;
}

void theme_defaults(theme_t *t) {
  memset(t, 0, sizeof(*t));
  t->bg       = rgba(0x08, 0x07, 0x0C, 0xFF);
  t->line     = rgba(0x2B, 0x27, 0x33, 0xFF);
  t->text     = rgba(0xF4, 0xEF, 0xE6, 0xFF);
  t->text_dim = rgba(0x9E, 0x96, 0x8A, 0xFF);
  t->accent   = rgba(0xFF, 0xB4, 0x5C, 0xFF);
  t->art_alpha   = 40;
  t->glass_tint  = 0;
  t->glass_blur  = 0;
  t->orbit_count = 9;
  t->planet_min  = 36;
  t->planet_max  = 140;
  t->disc_out    = 110;
  snprintf(t->font, sizeof(t->font), "assets/Inter-Regular.ttf");
  snprintf(t->font_bold, sizeof(t->font_bold), "assets/SpaceGrotesk-Bold.ttf");
  snprintf(t->font_serif, sizeof(t->font_serif), "assets/InstrumentSerif-Regular.ttf");
}

/* "#RRGGBB" o "#RRGGBBAA" */
static int parse_color(const char *s, SDL_Color *out) {
  unsigned int v;
  size_t n;
  if (*s == '#') s++;
  n = strlen(s);
  if ((n != 6 && n != 8) || sscanf(s, "%x", &v) != 1) return -1;
  if (n == 6) { v = (v << 8) | 0xFF; }
  out->r = (v >> 24) & 0xFF;
  out->g = (v >> 16) & 0xFF;
  out->b = (v >> 8) & 0xFF;
  out->a = v & 0xFF;
  return 0;
}

static char *trim(char *s) {
  char *e;
  while (isspace((unsigned char)*s)) s++;
  e = s + strlen(s);
  while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
  return s;
}

int theme_load(theme_t *t, const char *path) {
  char line[512];
  FILE *f = fopen(path, "r");
  if (!f) return -1;

  while (fgets(line, sizeof(line), f)) {
    char *eq, *key, *val;
    if (line[0] == ';' || line[0] == '#' || line[0] == '[') continue;
    if (!(eq = strchr(line, '='))) continue;
    *eq = 0;
    key = trim(line);
    val = trim(eq + 1);

    if      (!strcmp(key, "bg"))         parse_color(val, &t->bg);
    else if (!strcmp(key, "line"))        parse_color(val, &t->line);
    else if (!strcmp(key, "text"))        parse_color(val, &t->text);
    else if (!strcmp(key, "text_dim"))    parse_color(val, &t->text_dim);
    else if (!strcmp(key, "accent"))      parse_color(val, &t->accent);
    else if (!strcmp(key, "art_alpha"))   t->art_alpha = atoi(val);
    else if (!strcmp(key, "glass_tint"))  t->glass_tint = atoi(val);
    else if (!strcmp(key, "glass_blur"))  t->glass_blur = atoi(val);
    else if (!strcmp(key, "orbit_count")) t->orbit_count = atoi(val);
    else if (!strcmp(key, "planet_min"))  t->planet_min = atoi(val);
    else if (!strcmp(key, "planet_max"))  t->planet_max = atoi(val);
    else if (!strcmp(key, "disc_out"))    t->disc_out = atoi(val);
    else if (!strcmp(key, "font"))       snprintf(t->font, sizeof(t->font), "%s", val);
    else if (!strcmp(key, "font_bold"))  snprintf(t->font_bold, sizeof(t->font_bold), "%s", val);
    else if (!strcmp(key, "font_serif")) snprintf(t->font_serif, sizeof(t->font_serif), "%s", val);
  }
  fclose(f);
  if (t->orbit_count < 3) t->orbit_count = 3;
  if (t->orbit_count > 15) t->orbit_count = 15;
  return 0;
}
