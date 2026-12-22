/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef LUAKIT_REF_H
#define LUAKIT_REF_H

#include "luakit/core.h"
#include "luakit/value.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef long long luakit_ref_t;

LUAKIT_API luakit_ref_t luakit_ref_new(struct lua_State *L, int index);

LUAKIT_API luakit_status_t luakit_ref_call(luakit_t *kit, luakit_ref_t ref,
                                           const luakit_value_t *args, size_t nargs,
                                           luakit_result_fn on_result, void *data);

LUAKIT_API int luakit_ref_valid(luakit_t *kit, luakit_ref_t ref);

LUAKIT_API const char *luakit_ref_owner(luakit_t *kit, luakit_ref_t ref);

LUAKIT_API luakit_status_t luakit_ref_push(luakit_t *kit, luakit_ref_t ref);

LUAKIT_API void luakit_ref_free(luakit_t *kit, luakit_ref_t ref);

#ifdef __cplusplus
}
#endif

#endif
