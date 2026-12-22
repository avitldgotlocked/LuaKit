/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef LUAKIT_PLUGIN_H
#define LUAKIT_PLUGIN_H

#include <stddef.h>

#include "luakit/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  LUAKIT_PLUGIN_DISCOVERED,
  LUAKIT_PLUGIN_LOADED,
  LUAKIT_PLUGIN_FAILED,
} luakit_plugin_state_t;

typedef struct {
  const char *id;
  const char *name;
  const char *version;
  const char *description;
  const char *author;
  const char *dir;
  const char *error;
  luakit_plugin_state_t state;
  int enabled;
  int changed;
  const char *requirements;
  const char *luakit;
  const char *app;
} luakit_plugin_info_t;

LUAKIT_API luakit_status_t luakit_plugin_scan(luakit_t *kit, const char *dir);

LUAKIT_API luakit_status_t luakit_plugin_refresh(luakit_t *kit);

LUAKIT_API size_t luakit_plugin_count(luakit_t *kit);
LUAKIT_API luakit_status_t luakit_plugin_at(luakit_t *kit, size_t index, luakit_plugin_info_t *out);
LUAKIT_API luakit_status_t luakit_plugin_find(luakit_t *kit, const char *id,
                                              luakit_plugin_info_t *out);

LUAKIT_API luakit_status_t luakit_plugin_inspect(luakit_t *kit, const char *path,
                                                 luakit_plugin_info_t *out);

LUAKIT_API luakit_status_t luakit_plugin_set_enabled(luakit_t *kit, const char *id, int enabled);

LUAKIT_API luakit_status_t luakit_plugin_set_app_version(luakit_t *kit, const char *version);

LUAKIT_API luakit_status_t luakit_plugin_load(luakit_t *kit, const char *id);

LUAKIT_API luakit_status_t luakit_plugin_load_enabled(luakit_t *kit);

LUAKIT_API luakit_status_t luakit_plugin_unload(luakit_t *kit, const char *id);

LUAKIT_API luakit_status_t luakit_plugin_unload_all(luakit_t *kit);

typedef void (*luakit_plugin_fn)(luakit_t *kit, const char *id, void *data);
LUAKIT_API luakit_status_t luakit_plugin_set_unload_handler(luakit_t *kit, luakit_plugin_fn fn,
                                                            void *data);

LUAKIT_API const char *luakit_plugin_current(struct lua_State *L);

LUAKIT_API int luakit_lua_plugin_list(struct lua_State *L);
LUAKIT_API int luakit_lua_plugin_enable(struct lua_State *L);
LUAKIT_API int luakit_lua_plugin_disable(struct lua_State *L);

#ifdef __cplusplus
}
#endif

#endif
