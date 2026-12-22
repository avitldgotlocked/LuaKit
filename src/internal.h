/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef LUAKIT_INTERNAL_H
#define LUAKIT_INTERNAL_H

#include <stdio.h>

#include <lua.h>

#include "luakit/core.h"
#include "luakit/plugin.h"
#include "luakit/value.h"

#if LUA_VERSION_NUM < 504
#error "LuaKit needs Lua 5.4 or newer"
#endif

struct luakit {
  lua_State *L;
  luakit_options_t opts;
  luakit_status_t status;
  char *error;
  size_t error_size;
  const char *error_fixed;
  int emit_depth;
  int depth;
  luakit_plugin_fn plugin_unload;
  void *plugin_unload_data;
  int (*theme_resolve)(luakit_t *, const char *, char *, size_t, void *);
  void *theme_resolve_data;
};

typedef struct luakit_dir luakit_dir_t;

typedef struct {
  int is_file;
  long long mtime_sec;
  long long mtime_nsec;
  long long size;
} luakit_file_info_t;

FILE *luakit_internal_fopen(const char *path, const char *mode);
luakit_dir_t *luakit_internal_opendir(const char *path, int *error);
const char *luakit_internal_readdir(luakit_dir_t *d);
void luakit_internal_closedir(luakit_dir_t *d);
int luakit_internal_stat(const char *path, luakit_file_info_t *out);

extern const char luakit_internal_oom[];
luakit_status_t luakit_internal_fail(luakit_t *kit, luakit_status_t status,
                                     const char *message);
luakit_status_t luakit_internal_fail_top(luakit_t *kit, luakit_status_t status);
luakit_status_t luakit_internal_fail_prefixed(luakit_t *kit, luakit_status_t status,
                                              const char *prefix, const char *message);
luakit_status_t luakit_internal_fail_top_prefixed(luakit_t *kit, luakit_status_t status,
                                                  const char *prefix);
luakit_status_t luakit_internal_status(int rc);

typedef struct {
  const char *code;
  size_t len;
  const char *name;
  int rc;
} luakit_load_t;

luakit_status_t luakit_internal_load(luakit_t *kit, luakit_load_t *ld);
int luakit_internal_load_file(lua_State *L, const char *path);
luakit_status_t luakit_internal_call(luakit_t *kit);

int luakit_internal_pcall(luakit_t *kit, int nargs, int nresults);

luakit_status_t luakit_internal_push_env(luakit_t *kit, const char *seed);

luakit_status_t luakit_internal_run_in(luakit_t *kit, luakit_load_t *ld, int nresults);

luakit_status_t luakit_internal_load_table(luakit_t *kit, luakit_load_t *ld, const void *key,
                                           const char *seed);

luakit_status_t luakit_internal_drop_table(luakit_t *kit, const void *key);

typedef enum {
  LUAKIT_WANT_STRING,
  LUAKIT_WANT_INTEGER,
  LUAKIT_WANT_NUMBER,
  LUAKIT_WANT_BOOLEAN,
  LUAKIT_WANT_TABLE,
} luakit_want_t;

luakit_status_t luakit_internal_lookup(luakit_t *kit, const void *key, const char *what,
                                       const char *path, luakit_want_t want, void *out);

int luakit_internal_lua_get(lua_State *L, const void *key, const char *what);

void luakit_internal_event_swap_owner(lua_State *L);

lua_Integer luakit_internal_event_drop_owner(lua_State *L, int owner);

void luakit_internal_event_current(lua_State *L);

int luakit_internal_plugin_owner(lua_State *L);

int luakit_internal_is_name(const char *s, size_t n);

typedef struct {
  luakit_t *kit;
  const luakit_value_t *args;
  int nargs;
  luakit_result_fn on_result;
  void *data;
  luakit_status_t status;
} luakit_invoke_t;

void luakit_internal_push_value(lua_State *L, const luakit_value_t *value);
int luakit_internal_check_values(const luakit_value_t *values, size_t n);
int luakit_internal_deliver(lua_State *L, luakit_t *kit, int n, luakit_result_fn fn,
                            void *data);
int luakit_internal_invoke(lua_State *L, luakit_invoke_t *iv, const char *label);

void luakit_internal_ref_drop_owner(lua_State *L, int owner);
void luakit_internal_task_drop_owner(lua_State *L, int owner);

int luakit_internal_version_valid(const char *version);

int luakit_internal_constraint_check(const char *version, const char *constraint);

static inline luakit_t *luakit_from_state(lua_State *L) {
  return *(luakit_t **)lua_getextraspace(L);
}

#endif
