/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef LUAKIT_THEME_H
#define LUAKIT_THEME_H

#include "luakit/core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LUAKIT_THEME_EVENT "theme_changed"

LUAKIT_API luakit_status_t luakit_theme_load(luakit_t *kit, const char *path);

LUAKIT_API luakit_status_t luakit_theme_load_string(luakit_t *kit, const char *code,
                                                    const char *chunk);

LUAKIT_API luakit_status_t luakit_theme_clear(luakit_t *kit);

LUAKIT_API luakit_status_t luakit_theme_load_base(luakit_t *kit, const char *path);
LUAKIT_API luakit_status_t luakit_theme_load_base_string(luakit_t *kit, const char *code,
                                                         const char *chunk);
LUAKIT_API luakit_status_t luakit_theme_clear_base(luakit_t *kit);

LUAKIT_API int luakit_theme_loaded(const luakit_t *kit);

typedef int (*luakit_theme_resolve_fn)(luakit_t *kit, const char *name, char *path,
                                       size_t size, void *data);

LUAKIT_API void luakit_theme_set_resolver(luakit_t *kit, luakit_theme_resolve_fn fn,
                                          void *data);

LUAKIT_API luakit_status_t luakit_theme_lookup_string(luakit_t *kit, const char *path,
                                                      const char **out);
LUAKIT_API luakit_status_t luakit_theme_lookup_integer(luakit_t *kit, const char *path,
                                                       long long *out);
LUAKIT_API luakit_status_t luakit_theme_lookup_number(luakit_t *kit, const char *path, double *out);
LUAKIT_API luakit_status_t luakit_theme_lookup_boolean(luakit_t *kit, const char *path, int *out);

LUAKIT_API const char *luakit_theme_get_string(luakit_t *kit, const char *path,
                                               const char *fallback);
LUAKIT_API long long luakit_theme_get_integer(luakit_t *kit, const char *path, long long fallback);
LUAKIT_API double luakit_theme_get_number(luakit_t *kit, const char *path, double fallback);
LUAKIT_API int luakit_theme_get_boolean(luakit_t *kit, const char *path, int fallback);

LUAKIT_API luakit_status_t luakit_theme_push_table(luakit_t *kit, const char *path);

typedef struct {
  unsigned char r, g, b, a;
} luakit_color_t;

LUAKIT_API luakit_status_t luakit_color_parse(const char *text, luakit_color_t *out);

LUAKIT_API luakit_status_t luakit_theme_lookup_color(luakit_t *kit, const char *path,
                                                     luakit_color_t *out);
LUAKIT_API luakit_color_t luakit_theme_get_color(luakit_t *kit, const char *path,
                                                 luakit_color_t fallback);

LUAKIT_API int luakit_lua_theme_get(struct lua_State *L);

#ifdef __cplusplus
}
#endif

#endif
