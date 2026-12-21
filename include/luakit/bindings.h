/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef LUAKIT_BINDINGS_H
#define LUAKIT_BINDINGS_H

#include <lauxlib.h>
#include <lua.h>

#include "luakit/core.h"

#ifdef __cplusplus
extern "C" {
#endif

LUAKIT_API luakit_status_t luakit_register_function(luakit_t *kit, const char *name,
                                                    lua_CFunction fn);

LUAKIT_API luakit_status_t luakit_register_functions(luakit_t *kit, const luaL_Reg *functions);

LUAKIT_API luakit_status_t luakit_register_namespace(luakit_t *kit, const char *ns,
                                                     const luaL_Reg *functions);

#ifdef __cplusplus
}
#endif

#endif
