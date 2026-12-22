/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef LUAKIT_BINDINGS_H
#define LUAKIT_BINDINGS_H

#include <lauxlib.h>
#include <lua.h>

#include "luakit/core.h"
#include "luakit/value.h"

#ifdef __cplusplus
extern "C" {
#endif

LUAKIT_API luakit_status_t luakit_register_function(luakit_t *kit, const char *name,
                                                    lua_CFunction fn);

LUAKIT_API luakit_status_t luakit_register_functions(luakit_t *kit, const luaL_Reg *functions);

LUAKIT_API luakit_status_t luakit_register_namespace(luakit_t *kit, const char *ns,
                                                     const luaL_Reg *functions);

LUAKIT_API luakit_status_t luakit_register_functions_data(luakit_t *kit,
                                                          const luaL_Reg *functions,
                                                          void *data);

LUAKIT_API luakit_status_t luakit_register_namespace_data(luakit_t *kit, const char *ns,
                                                          const luaL_Reg *functions,
                                                          void *data);

LUAKIT_API void *luakit_binding_data(lua_State *L);

typedef struct {
  const char *name;
  luakit_value_t value;
} luakit_constant_t;

LUAKIT_API luakit_status_t luakit_register_constants(luakit_t *kit, const char *ns,
                                                     const luakit_constant_t *constants);

LUAKIT_API luakit_status_t luakit_class_define(luakit_t *kit, const char *name,
                                               const luaL_Reg *methods,
                                               const luaL_Reg *metamethods, void *data);

LUAKIT_API void *luakit_class_new(lua_State *L, const char *name, size_t size);

LUAKIT_API void *luakit_class_check(lua_State *L, int index, const char *name);

LUAKIT_API void *luakit_class_test(lua_State *L, int index, const char *name);

#ifdef __cplusplus
}
#endif

#endif
