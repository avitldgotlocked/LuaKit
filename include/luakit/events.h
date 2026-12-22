/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef LUAKIT_EVENTS_H
#define LUAKIT_EVENTS_H

#include "luakit/core.h"
#include "luakit/value.h"

#ifdef __cplusplus
extern "C" {
#endif

LUAKIT_API luakit_status_t luakit_event_emit(luakit_t *kit, const char *event,
                                             const luakit_value_t *args,
                                             size_t nargs);


LUAKIT_API luakit_status_t luakit_event_emit_results(luakit_t *kit, const char *event,
                                                     const luakit_value_t *args, size_t nargs,
                                                     luakit_result_fn on_result, void *data);

LUAKIT_API luakit_status_t luakit_event_clear(luakit_t *kit, const char *event);

LUAKIT_API luakit_status_t luakit_event_declare(luakit_t *kit, const char *event);

LUAKIT_API luakit_status_t luakit_event_set_strict(luakit_t *kit, int strict);

LUAKIT_API int luakit_lua_event_on(struct lua_State *L);
LUAKIT_API int luakit_lua_event_off(struct lua_State *L);

LUAKIT_API int luakit_lua_event_list(struct lua_State *L);

#ifdef __cplusplus
}
#endif

#endif
