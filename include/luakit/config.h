/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef LUAKIT_CONFIG_H
#define LUAKIT_CONFIG_H

#include "luakit/core.h"

#ifdef __cplusplus
extern "C" {
#endif

LUAKIT_API luakit_status_t luakit_config_load(luakit_t *kit, const char *path);

LUAKIT_API luakit_status_t luakit_config_load_string(luakit_t *kit, const char *code,
                                                     const char *chunk);

LUAKIT_API luakit_status_t luakit_config_lookup_string(luakit_t *kit, const char *path,
                                                       const char **out);
LUAKIT_API luakit_status_t luakit_config_lookup_integer(luakit_t *kit, const char *path,
                                                        long long *out);
LUAKIT_API luakit_status_t luakit_config_lookup_number(luakit_t *kit, const char *path,
                                                       double *out);
LUAKIT_API luakit_status_t luakit_config_lookup_boolean(luakit_t *kit, const char *path, int *out);

LUAKIT_API const char *luakit_config_get_string(luakit_t *kit, const char *path,
                                                const char *fallback);
LUAKIT_API long long luakit_config_get_integer(luakit_t *kit, const char *path, long long fallback);
LUAKIT_API double luakit_config_get_number(luakit_t *kit, const char *path, double fallback);
LUAKIT_API int luakit_config_get_boolean(luakit_t *kit, const char *path, int fallback);

LUAKIT_API luakit_status_t luakit_config_push_table(luakit_t *kit, const char *path);

LUAKIT_API int luakit_lua_config_get(struct lua_State *L);

LUAKIT_API luakit_status_t luakit_serialize(luakit_t *kit, int index);

LUAKIT_API int luakit_lua_serialize(struct lua_State *L);

#ifdef __cplusplus
}
#endif

#endif
