/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef LUAKIT_TASK_H
#define LUAKIT_TASK_H

#include "luakit/core.h"
#include "luakit/value.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef long long luakit_task_t;

LUAKIT_API int luakit_lua_async(struct lua_State *L);

LUAKIT_API luakit_task_t luakit_task_current(struct lua_State *L);

LUAKIT_API luakit_status_t luakit_task_resume(luakit_t *kit, luakit_task_t task,
                                              const luakit_value_t *values, size_t nvalues);

LUAKIT_API luakit_status_t luakit_task_cancel(luakit_t *kit, luakit_task_t task);

#ifdef __cplusplus
}
#endif

#endif
