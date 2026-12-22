/* SPDX-License-Identifier: BSD-2-Clause */
#include "internal.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <lauxlib.h>

#include "luakit/plugin.h"

static const char k_key = 0;

enum { LIST = 1, BYID, ENVS, LOADED, DIRS, ROOTS, GRAVE, APPVER, INSPECT };

#define DIR_HANDLE "luakit.dir"

typedef struct {
  const char *key;
  const char *dir;
  const char *meta;
  const char *label;
  const char *id;
  const char *entry;
} found_t;

typedef struct {
  luakit_status_t status;
  char message[384];
  int requirement;
} result_t;

static int refuse(result_t *r, luakit_status_t status, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(r->message, sizeof(r->message), fmt, ap);
  va_end(ap);
  r->status = status;
  return 0;
}

static luakit_status_t report(luakit_t *kit, int rc, const result_t *r) {
  if (rc != LUA_OK) {
    return luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  if (r->status != LUAKIT_OK) {
    return luakit_internal_fail(kit, r->status, r->message);
  }
  return LUAKIT_OK;
}

static void push_plugins(lua_State *L) {
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, &k_key) == LUA_TTABLE) {
    return;
  }
  lua_pop(L, 1);
  lua_createtable(L, INSPECT, 0);
  for (int i = LIST; i <= GRAVE; i++) {
    lua_newtable(L);
    lua_rawseti(L, -2, i);
  }
  lua_pushboolean(L, 0);
  lua_rawseti(L, -2, APPVER);
  lua_pushboolean(L, 0);
  lua_rawseti(L, -2, INSPECT);
  lua_pushvalue(L, -1);
  lua_rawsetp(L, LUA_REGISTRYINDEX, &k_key);
}

static int push_record(lua_State *L, int p, const char *id) {
  lua_rawgeti(L, p, BYID);
  lua_pushstring(L, id);
  int t = lua_rawget(L, -2);
  lua_remove(L, -2);
  return t == LUA_TTABLE;
}

static int bool_field(lua_State *L, int rec, const char *key) {
  lua_getfield(L, rec, key);
  int b = lua_toboolean(L, -1);
  lua_pop(L, 1);
  return b;
}

static lua_Integer int_field(lua_State *L, int rec, const char *key) {
  lua_getfield(L, rec, key);
  lua_Integer i = lua_tointeger(L, -1);
  lua_pop(L, 1);
  return i;
}

static const char *string_field(lua_State *L, int rec, const char *key) {
  lua_getfield(L, rec, key);
  const char *s = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : NULL;
  lua_pop(L, 1);
  return s;
}

static void append(lua_State *L, int arr) {
  lua_rawseti(L, arr, (lua_Integer)lua_rawlen(L, arr) + 1);
}

static void array_remove(lua_State *L, int arr, int val) {
  lua_Integer n = (lua_Integer)lua_rawlen(L, arr);
  lua_Integer at = 0;
  for (lua_Integer i = 1; i <= n; i++) {
    lua_rawgeti(L, arr, i);
    if (!at && lua_rawequal(L, -1, val)) {
      at = i;
      lua_pop(L, 1);
      continue;
    }
    if (at) {
      lua_rawseti(L, arr, i - 1);
    } else {
      lua_pop(L, 1);
    }
  }
  if (at) {
    lua_pushnil(L);
    lua_rawseti(L, arr, n);
  }
}

static int compare_names(const void *a, const void *b) {
  return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static void sort_strings(lua_State *L, int arr) {
  lua_Integer n = (lua_Integer)lua_rawlen(L, arr);
  if (n < 2) {
    return;
  }
  const char **v = lua_newuserdatauv(L, (size_t)n * sizeof(*v), 0);
  for (lua_Integer i = 1; i <= n; i++) {
    lua_rawgeti(L, arr, i);
    v[i - 1] = lua_tostring(L, -1);
    lua_pop(L, 1);
  }
  qsort(v, (size_t)n, sizeof(*v), compare_names);
  lua_createtable(L, (int)n, 0);
  for (lua_Integer i = 1; i <= n; i++) {
    lua_pushstring(L, v[i - 1]);
    lua_rawseti(L, -2, i);
  }
  lua_replace(L, arr);
  lua_pop(L, 1);
}

static void owner_by_env(lua_State *L) {
  lua_Debug ar;
  for (int level = 1; lua_getstack(L, level, &ar); level++) {
    lua_getinfo(L, "Sf", &ar);
    if (strcmp(ar.what, "C") == 0) {
      lua_pop(L, 1);
      continue;
    }
    const char *name;
    for (int i = 1; (name = lua_getupvalue(L, -1, i)) != NULL; i++) {
      if (strcmp(name, "_ENV") != 0) {
        lua_pop(L, 1);
        continue;
      }
      if (lua_rawgetp(L, LUA_REGISTRYINDEX, &k_key) != LUA_TTABLE) {
        lua_pop(L, 3);
        lua_pushnil(L);
        return;
      }
      lua_rawgeti(L, -1, ENVS);
      lua_pushvalue(L, -3);
      lua_rawget(L, -2);
      lua_replace(L, -5);
      lua_pop(L, 3);
      return;
    }
    lua_pop(L, 1);
  }
  lua_pushnil(L);
}

int luakit_internal_plugin_owner(lua_State *L) {
  owner_by_env(L);
  if (lua_isnil(L, -1)) {
    lua_pop(L, 1);
    luakit_internal_event_current(L);
  }
  if (lua_type(L, -1) != LUA_TSTRING) {
    return 0;
  }
  int active = 0;
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, &k_key) == LUA_TTABLE) {
    lua_rawgeti(L, -1, BYID);
    lua_pushvalue(L, -3);
    if (lua_rawget(L, -2) == LUA_TTABLE) {
      int rec = lua_gettop(L);
      active = int_field(L, rec, "state") == LUAKIT_PLUGIN_LOADED || bool_field(L, rec, "busy");
    }
    lua_pop(L, 3);
  } else {
    lua_pop(L, 1);
  }
  return active ? 1 : -1;
}

const char *luakit_plugin_current(lua_State *L) {
  if (!L || !lua_checkstack(L, 8)) {
    return NULL;
  }
  int top = lua_gettop(L);
  const char *id = luakit_internal_plugin_owner(L) == 1 ? lua_tostring(L, -1) : NULL;
  lua_settop(L, top);
  return id;
}

static int l_swap(lua_State *L) {
  if (lua_type(L, 1) == LUA_TLIGHTUSERDATA) {
    const char *id = lua_touserdata(L, 1);
    lua_settop(L, 0);
    push_plugins(L);
    if (id && push_record(L, 1, id)) {
      lua_getfield(L, -1, "id");
    } else {
      lua_pushnil(L);
    }
    lua_replace(L, 1);
    lua_settop(L, 1);
  }
  luakit_internal_event_swap_owner(L);
  return 1;
}

static luakit_status_t enter(luakit_t *kit, const char *id) {
  lua_pushcfunction(kit->L, l_swap);
  lua_pushlightuserdata(kit->L, (void *)id);
  int rc = lua_pcall(kit->L, 1, 1, 0);
  return rc == LUA_OK ? LUAKIT_OK : luakit_internal_fail_top(kit, luakit_internal_status(rc));
}

static void leave(luakit_t *kit) {
  lua_pushcfunction(kit->L, l_swap);
  lua_insert(kit->L, -2);
  if (lua_pcall(kit->L, 1, 1, 0) == LUA_OK) {
    lua_pop(kit->L, 1);
  } else {
    luakit_internal_fail_top(kit, LUAKIT_ERR_MEMORY);
  }
}

static int take(lua_State *L, int meta, int rec, const char *key, int required, result_t *r,
                const char *label) {
  lua_pushstring(L, key);
  int t = lua_rawget(L, meta);
  if (t == LUA_TNIL && !required) {
    lua_pop(L, 1);
    lua_pushboolean(L, 0);
    lua_setfield(L, rec, key);
    return 1;
  }
  if (t != LUA_TSTRING) {
    return refuse(r, LUAKIT_ERR_TYPE, "%.256s: '%s' is a %s value, expected a string", label,
                  key, lua_typename(L, t));
  }
  lua_setfield(L, rec, key);
  return 1;
}

static int is_relative_path(const char *p) {
  if (!*p || p[0] == '/') {
    return 0;
  }
  for (const char *s = p; s; s = strchr(s, '/') ? strchr(s, '/') + 1 : NULL) {
    if (s[0] == '.' && s[1] == '.' && (s[2] == '/' || s[2] == '\0')) {
      return 0;
    }
  }
  return 1;
}

static int is_constraint(const char *c) {
  return luakit_internal_constraint_check("0.0.0", c) >= 0;
}

static int take_requires(lua_State *L, int meta, result_t *r, const char *label) {
  lua_newtable(L);
  int ids = lua_gettop(L);
  lua_newtable(L);
  int keyed = lua_gettop(L);
  lua_newtable(L);
  int constraints = lua_gettop(L);
  lua_pushliteral(L, "requires");
  int t = lua_rawget(L, meta);
  if (t == LUA_TNIL) {
    lua_pop(L, 1);
    lua_remove(L, keyed);
    return 1;
  }
  if (t != LUA_TTABLE) {
    return refuse(r, LUAKIT_ERR_TYPE, "%.256s: 'requires' is a %s value, expected a table",
                  label, lua_typename(L, t));
  }
  int req = lua_gettop(L);
  lua_Integer n = (lua_Integer)lua_rawlen(L, req);
  lua_pushnil(L);
  while (lua_next(L, req)) {
    size_t len;
    if (lua_isinteger(L, -2) && lua_tointeger(L, -2) >= 1 && lua_tointeger(L, -2) <= n) {
      if (lua_type(L, -1) != LUA_TSTRING) {
        return refuse(r, LUAKIT_ERR_TYPE, "%.256s: requires[%d] is a %s value, expected a "
                      "plugin id", label, (int)lua_tointeger(L, -2), luaL_typename(L, -1));
      }
      const char *id = lua_tolstring(L, -1, &len);
      if (!luakit_internal_is_name(id, len)) {
        return refuse(r, LUAKIT_ERR_PLUGIN, "%.256s: invalid plugin id '%.64s' in requires",
                      label, id);
      }
      lua_pop(L, 1);
      continue;
    }
    if (lua_type(L, -2) != LUA_TSTRING || lua_type(L, -1) != LUA_TSTRING) {
      return refuse(r, LUAKIT_ERR_TYPE, "%.256s: requires entries must be ids or id = "
                    "\"constraint\"", label);
    }
    const char *id = lua_tolstring(L, -2, &len);
    if (!luakit_internal_is_name(id, len)) {
      return refuse(r, LUAKIT_ERR_PLUGIN, "%.256s: invalid plugin id '%.64s' in requires",
                    label, id);
    }
    if (!is_constraint(lua_tostring(L, -1))) {
      return refuse(r, LUAKIT_ERR_PLUGIN, "%.256s: invalid version constraint '%.64s' for "
                    "'%.64s'", label, lua_tostring(L, -1), id);
    }
    lua_pushvalue(L, -2);
    lua_insert(L, -2);
    lua_rawset(L, constraints);
    lua_pushvalue(L, -1);
    append(L, keyed);
  }
  for (lua_Integer i = 1; i <= n; i++) {
    lua_rawgeti(L, req, i);
    append(L, ids);
  }
  lua_pop(L, 1);
  sort_strings(L, keyed);
  lua_Integer k = (lua_Integer)lua_rawlen(L, keyed);
  for (lua_Integer i = 1; i <= k; i++) {
    lua_rawgeti(L, keyed, i);
    append(L, ids);
  }
  lua_remove(L, keyed);
  return 1;
}

static int build_record(lua_State *L, int meta, const found_t *f, result_t *r) {
  const char *dir = f->dir, *label = f->label;
  lua_createtable(L, 0, 24);
  int rec = lua_gettop(L);
  static const char *const k_optional[] = {"version", "description", "author", "entry",
                                           "luakit",  "app",         NULL};
  if (!take(L, meta, rec, "id", 1, r, label) || !take(L, meta, rec, "name", 1, r, label)) {
    return 0;
  }
  for (int i = 0; k_optional[i]; i++) {
    if (!take(L, meta, rec, k_optional[i], 0, r, label)) {
      return 0;
    }
  }
  size_t idlen;
  lua_getfield(L, rec, "id");
  const char *id = lua_tolstring(L, -1, &idlen);
  lua_pop(L, 1);
  if (!luakit_internal_is_name(id, idlen)) {
    return refuse(r, LUAKIT_ERR_PLUGIN, "%.256s: invalid plugin id '%.64s'", label, id);
  }
  const char *version = string_field(L, rec, "version");
  if (version && !luakit_internal_version_valid(version)) {
    return refuse(r, LUAKIT_ERR_PLUGIN, "%.256s: invalid version '%.64s'", label, version);
  }
  static const char *const k_constraints[] = {"luakit", "app", NULL};
  for (int i = 0; k_constraints[i]; i++) {
    const char *c = string_field(L, rec, k_constraints[i]);
    if (c && !is_constraint(c)) {
      return refuse(r, LUAKIT_ERR_PLUGIN, "%.256s: invalid version constraint '%.64s' for "
                    "%s", label, c, k_constraints[i]);
    }
  }
  const char *entry = string_field(L, rec, "entry");
  if (!entry) {
    entry = "main.lua";
  }
  if (!is_relative_path(entry)) {
    return refuse(r, LUAKIT_ERR_PLUGIN,
                  "%.256s: entry '%.64s' must be a path inside the plugin's directory", label,
                  entry);
  }
  lua_pushfstring(L, "%s/%s", dir, entry);
  lua_setfield(L, rec, "entry");
  if (!take_requires(L, meta, r, label)) {
    return 0;
  }
  lua_setfield(L, rec, "constraints");
  lua_setfield(L, rec, "requires");

  lua_getfield(L, rec, "requires");
  int reqs = lua_gettop(L);
  lua_getfield(L, rec, "constraints");
  int cons = lua_gettop(L);
  luaL_Buffer b;
  luaL_buffinit(L, &b);
  static const char *const k_sig[] = {"id",    "name",   "version", "description", "author",
                                      "entry", "luakit", "app",     NULL};
  for (int i = 0; k_sig[i]; i++) {
    const char *v = string_field(L, rec, k_sig[i]);
    luaL_addstring(&b, v ? v : "");
    luaL_addchar(&b, '\n');
  }
  lua_Integer n = (lua_Integer)lua_rawlen(L, reqs);
  for (lua_Integer i = 1; i <= n; i++) {
    lua_rawgeti(L, reqs, i);
    lua_pushvalue(L, -1);
    lua_rawget(L, cons);
    const char *c = lua_tostring(L, -1);
    const char *dep = lua_tostring(L, -2);
    lua_pop(L, 2);
    luaL_addstring(&b, dep);
    luaL_addchar(&b, '=');
    luaL_addstring(&b, c ? c : "*");
    luaL_addchar(&b, '\n');
  }
  luaL_pushresult(&b);
  lua_setfield(L, rec, "signature");
  luaL_buffinit(L, &b);
  for (lua_Integer i = 1; i <= n; i++) {
    lua_rawgeti(L, reqs, i);
    lua_pushvalue(L, -1);
    lua_rawget(L, cons);
    const char *c = lua_tostring(L, -1);
    const char *dep = lua_tostring(L, -2);
    lua_pop(L, 2);
    if (i > 1) {
      luaL_addstring(&b, ", ");
    }
    luaL_addstring(&b, dep);
    if (c) {
      luaL_addchar(&b, ' ');
      luaL_addstring(&b, c);
    }
  }
  luaL_pushresult(&b);
  if (n == 0) {
    lua_pop(L, 1);
    lua_pushboolean(L, 0);
  }
  lua_setfield(L, rec, "requires_text");
  lua_settop(L, rec);

  lua_pushstring(L, dir);
  lua_setfield(L, rec, "dir");
  lua_pushstring(L, f->key);
  lua_setfield(L, rec, "key");
  lua_pushboolean(L, 1);
  lua_setfield(L, rec, "enabled");
  lua_pushinteger(L, LUAKIT_PLUGIN_DISCOVERED);
  lua_setfield(L, rec, "state");
  static const char *const k_later[] = {"error", "env", "plugin", "busy", "changed", "stamp",
                                        NULL};
  for (int i = 0; k_later[i]; i++) {
    lua_pushboolean(L, 0);
    lua_setfield(L, rec, k_later[i]);
  }
  return 1;
}

static int insert_record(lua_State *L, int list, int byid, int dirs, int rec, result_t *r,
                         const char *label) {
  lua_getfield(L, rec, "id");
  int id = lua_gettop(L);
  lua_pushvalue(L, id);
  if (lua_rawget(L, byid) == LUA_TTABLE) {
    if (!lua_rawequal(L, -1, rec)) {
      lua_getfield(L, -1, "dir");
      return refuse(r, LUAKIT_ERR_EXISTS,
                    "%.256s: plugin id '%.64s' is already used by %.256s", label,
                    lua_tostring(L, id), lua_tostring(L, -1));
    }
    lua_pop(L, 1);
  } else {
    lua_pop(L, 1);
    lua_pushvalue(L, id);
    lua_pushvalue(L, rec);
    lua_rawset(L, byid);
  }
  lua_pushvalue(L, id);
  append(L, list);
  lua_getfield(L, rec, "key");
  lua_pushvalue(L, id);
  lua_rawset(L, dirs);
  lua_pop(L, 1);
  return 1;
}

static int l_dir_gc(lua_State *L) {
  luakit_dir_t **d = luaL_checkudata(L, 1, DIR_HANDLE);
  if (*d) {
    luakit_internal_closedir(*d);
    *d = NULL;
  }
  return 0;
}

static int l_list(lua_State *L) {
  const char *dir = lua_touserdata(L, 1);
  result_t *r = lua_touserdata(L, 2);
  luakit_dir_t **d = lua_newuserdatauv(L, sizeof(*d), 0);
  *d = NULL;
  if (luaL_newmetatable(L, DIR_HANDLE)) {
    lua_pushcfunction(L, l_dir_gc);
    lua_setfield(L, -2, "__gc");
  }
  lua_setmetatable(L, -2);
  int error = 0;
  *d = luakit_internal_opendir(dir, &error);
  if (!*d) {
    if (error == ENOENT) {
      lua_newtable(L);
      return 1;
    }
    if (error == ENOMEM) {
      return luaL_error(L, "%s", luakit_internal_oom);
    }
    return refuse(r, LUAKIT_ERR_FILE, "cannot open plugin directory %.256s: %s", dir,
                  strerror(error));
  }
  lua_newtable(L);
  int names = lua_gettop(L);
  const char *name;
  while ((name = luakit_internal_readdir(*d)) != NULL) {
    if (name[0] != '.') {
      lua_pushstring(L, name);
      append(L, names);
    }
  }
  luakit_internal_closedir(*d);
  *d = NULL;
  sort_strings(L, names);
  return 1;
}

typedef luakit_status_t (*each_fn)(luakit_t *kit, const found_t *f, void *data);

static int is_file(const char *path) {
  luakit_file_info_t info;
  return luakit_internal_stat(path, &info) == 0 && info.is_file;
}

static luakit_status_t each_plugin_dir(luakit_t *kit, const char *dir, each_fn fn,
                                       void *data) {
  lua_State *L = kit->L;
  result_t r = {LUAKIT_OK, "", 0};
  lua_pushcfunction(L, l_list);
  lua_pushlightuserdata(L, (void *)dir);
  lua_pushlightuserdata(L, &r);
  int rc = lua_pcall(L, 2, 1, 0);
  if (rc != LUA_OK || r.status != LUAKIT_OK) {
    if (rc == LUA_OK) {
      lua_pop(L, 1);
    }
    return report(kit, rc, &r);
  }
  luakit_status_t last = LUAKIT_OK;
  lua_Integer n = (lua_Integer)lua_rawlen(L, -1);
  for (lua_Integer i = 1; i <= n; i++) {
    lua_rawgeti(L, -1, i);
    const char *name = lua_tostring(L, -1);
    lua_pop(L, 1);
    char path[4096], meta[4096], id[256];
    int a = snprintf(path, sizeof(path), "%s/%s", dir, name);
    int b = snprintf(meta, sizeof(meta), "%s/%s/plugin.lua", dir, name);
    if (a < 0 || b < 0 || (size_t)b >= sizeof(meta)) {
      last = luakit_internal_fail(kit, LUAKIT_ERR_FILE, "plugin path too long");
      continue;
    }
    found_t f = {path, path, meta, meta, NULL, NULL};
    size_t len = strlen(name);
    if (!is_file(meta)) {
      snprintf(meta, sizeof(meta), "%s/%s/init.lua", dir, name);
      if (is_file(meta)) {
        f = (found_t){path, path, NULL, meta, name, "init.lua"};
      } else if (len > 4 && strcmp(name + len - 4, ".lua") == 0 && is_file(path) &&
                 len - 4 < sizeof(id)) {
        memcpy(id, name, len - 4);
        id[len - 4] = '\0';
        f = (found_t){path, dir, NULL, path, id, name};
      } else {
        continue;
      }
    }
    luakit_status_t status = fn(kit, &f, data);
    if (status != LUAKIT_OK) {
      last = status;
    }
  }
  lua_pop(L, 1);
  return last;
}

static int l_add_root(lua_State *L) {
  const char *dir = lua_touserdata(L, 1);
  push_plugins(L);
  lua_rawgeti(L, -1, ROOTS);
  lua_Integer n = (lua_Integer)lua_rawlen(L, -1);
  for (lua_Integer i = 1; i <= n; i++) {
    lua_rawgeti(L, -1, i);
    int same = strcmp(lua_tostring(L, -1), dir) == 0;
    lua_pop(L, 1);
    if (same) {
      return 0;
    }
  }
  lua_pushstring(L, dir);
  append(L, -2);
  return 0;
}

static int l_known(lua_State *L) {
  const char *dir = lua_touserdata(L, 1);
  push_plugins(L);
  lua_rawgeti(L, -1, DIRS);
  lua_pushstring(L, dir);
  lua_pushboolean(L, lua_rawget(L, -2) != LUA_TNIL);
  return 1;
}

static int l_register(lua_State *L) {
  result_t *r = lua_touserdata(L, 1);
  const found_t *f = lua_touserdata(L, 2);
  push_plugins(L);
  if (!build_record(L, 3, f, r)) {
    return 0;
  }
  int rec = lua_gettop(L);
  lua_rawgeti(L, 4, LIST);
  lua_rawgeti(L, 4, BYID);
  lua_rawgeti(L, 4, DIRS);
  insert_record(L, rec + 1, rec + 2, rec + 3, rec, r, f->label);
  return 0;
}

static int l_implied_metadata(lua_State *L) {
  const found_t *f = lua_touserdata(L, 1);
  lua_createtable(L, 0, 3);
  lua_pushstring(L, f->id);
  lua_setfield(L, -2, "id");
  lua_pushstring(L, f->id);
  lua_setfield(L, -2, "name");
  lua_pushstring(L, f->entry);
  lua_setfield(L, -2, "entry");
  return 1;
}

static luakit_status_t read_metadata(luakit_t *kit, const found_t *f) {
  if (f->meta) {
    luakit_load_t ld = {NULL, 0, f->meta, LUA_OK};
    return luakit_internal_load_table(kit, &ld, NULL, NULL);
  }
  lua_pushcfunction(kit->L, l_implied_metadata);
  lua_pushlightuserdata(kit->L, (void *)f);
  int rc = lua_pcall(kit->L, 1, 1, 0);
  return rc == LUA_OK ? LUAKIT_OK : luakit_internal_fail_top(kit, luakit_internal_status(rc));
}

static luakit_status_t call_with(luakit_t *kit, lua_CFunction fn, const found_t *f, int n) {
  lua_State *L = kit->L;
  result_t r = {LUAKIT_OK, "", 0};
  lua_pushcfunction(L, fn);
  lua_pushlightuserdata(L, &r);
  lua_pushlightuserdata(L, (void *)f);
  lua_rotate(L, -(n + 3), 3);
  int rc = lua_pcall(L, n + 2, 0, 0);
  return report(kit, rc, &r);
}

static luakit_status_t scan_one(luakit_t *kit, const found_t *f, void *data) {
  (void)data;
  lua_State *L = kit->L;
  lua_pushcfunction(L, l_known);
  lua_pushlightuserdata(L, (void *)f->key);
  int rc = lua_pcall(L, 1, 1, 0);
  if (rc != LUA_OK) {
    return luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  int known = lua_toboolean(L, -1);
  lua_pop(L, 1);
  if (known) {
    return LUAKIT_OK;
  }
  luakit_status_t status = read_metadata(kit, f);
  if (status != LUAKIT_OK) {
    return status;
  }
  return call_with(kit, l_register, f, 1);
}

luakit_status_t luakit_plugin_scan(luakit_t *kit, const char *dir) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  if (!dir) {
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, "luakit_plugin_scan: dir is NULL");
  }
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 12)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  lua_pushcfunction(L, l_add_root);
  lua_pushlightuserdata(L, (void *)dir);
  int rc = lua_pcall(L, 1, 0, 0);
  if (rc != LUA_OK) {
    return luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  return each_plugin_dir(kit, dir, scan_one, NULL);
}

static void push_stamp(lua_State *L, const char *entry) {
  luakit_file_info_t info;
  if (!entry || luakit_internal_stat(entry, &info) != 0) {
    lua_pushboolean(L, 0);
    return;
  }
  lua_pushfstring(L, "%I.%I:%I", (LUAI_UACINT)info.mtime_sec, (LUAI_UACINT)info.mtime_nsec,
                  (LUAI_UACINT)info.size);
}

enum { NEW_LIST = 1, NEW_BYID, NEW_DIRS, NEW_PENDING, NEW_ROOTS, NEW_COUNT = NEW_ROOTS };

static int l_refresh_begin(lua_State *L) {
  lua_settop(L, 0);
  push_plugins(L);
  int p = 1;
  for (int i = 0; i < 4; i++) {
    lua_newtable(L);
  }
  lua_rawgeti(L, p, BYID);
  lua_pushnil(L);
  while (lua_next(L, -2)) {
    if (int_field(L, -1, "state") == LUAKIT_PLUGIN_LOADED || bool_field(L, -1, "busy")) {
      lua_pushvalue(L, -2);
      lua_pushvalue(L, -2);
      lua_rawset(L, 1 + NEW_BYID);
      lua_pushvalue(L, -2);
      lua_pushboolean(L, 1);
      lua_rawset(L, 1 + NEW_PENDING);
    }
    lua_pop(L, 1);
  }
  lua_pop(L, 1);
  lua_newtable(L);
  lua_rawgeti(L, p, ROOTS);
  lua_Integer n = (lua_Integer)lua_rawlen(L, -1);
  for (lua_Integer i = 1; i <= n; i++) {
    lua_rawgeti(L, -1, i);
    lua_rawseti(L, 6, i);
  }
  lua_pop(L, 1);
  lua_remove(L, p);
  return NEW_COUNT;
}

static int l_refresh_add(lua_State *L) {
  result_t *r = lua_touserdata(L, 1);
  const found_t *f = lua_touserdata(L, 2);
  const char *label = f->label;
  const int meta = 3, base = 3;
  push_plugins(L);
  int p = lua_gettop(L);
  lua_rawgeti(L, p, DIRS);
  lua_pushstring(L, f->key);
  lua_rawget(L, -2);
  int old = 0;
  if (lua_type(L, -1) == LUA_TSTRING) {
    lua_rawgeti(L, p, BYID);
    lua_insert(L, -2);
    lua_rawget(L, -2);
    if (lua_istable(L, -1)) {
      old = lua_gettop(L);
    }
  }
  int loaded = old && (int_field(L, old, "state") == LUAKIT_PLUGIN_LOADED ||
                       bool_field(L, old, "busy"));
  int built = 0;
  if (!lua_isnil(L, meta)) {
    built = build_record(L, meta, f, r);
  }
  int rec = built ? lua_gettop(L) : 0;
  if (loaded) {
    int changed = !built;
    if (built) {
      lua_getfield(L, rec, "signature");
      lua_getfield(L, old, "signature");
      changed = !lua_rawequal(L, -1, -2);
      lua_pop(L, 2);
      lua_getfield(L, old, "entry");
      push_stamp(L, lua_tostring(L, -1));
      lua_getfield(L, old, "stamp");
      changed = changed || !lua_rawequal(L, -1, -2);
      lua_pop(L, 3);
    }
    lua_pushboolean(L, changed);
    lua_setfield(L, old, "changed");
    lua_getfield(L, old, "id");
    lua_pushnil(L);
    lua_rawset(L, base + NEW_PENDING);
    r->status = LUAKIT_OK;
    return insert_record(L, base + NEW_LIST, base + NEW_BYID, base + NEW_DIRS, old, r, label);
  }
  if (!built) {
    return 0;
  }
  if (old) {
    lua_getfield(L, rec, "signature");
    lua_getfield(L, old, "signature");
    int same = lua_rawequal(L, -1, -2);
    lua_pop(L, 2);
    if (same) {
      return insert_record(L, base + NEW_LIST, base + NEW_BYID, base + NEW_DIRS, old, r,
                           label);
    }
  }
  lua_getfield(L, rec, "id");
  if (push_record(L, p, lua_tostring(L, -1))) {
    lua_getfield(L, -1, "enabled");
    lua_setfield(L, rec, "enabled");
  }
  lua_settop(L, rec);
  return insert_record(L, base + NEW_LIST, base + NEW_BYID, base + NEW_DIRS, rec, r, label);
}

static int l_refresh_finish(lua_State *L) {
  push_plugins(L);
  int p = lua_gettop(L);
  lua_pushnil(L);
  while (lua_next(L, NEW_PENDING)) {
    lua_pop(L, 1);
    lua_pushvalue(L, -1);
    lua_rawget(L, NEW_BYID);
    lua_pushboolean(L, 1);
    lua_setfield(L, -2, "changed");
    lua_pushvalue(L, -2);
    append(L, NEW_LIST);
    lua_getfield(L, -1, "key");
    lua_pushvalue(L, -3);
    lua_rawset(L, NEW_DIRS);
    lua_pop(L, 1);
  }
  lua_rawgeti(L, p, GRAVE);
  int grave = lua_gettop(L);
  lua_rawgeti(L, p, BYID);
  lua_pushnil(L);
  while (lua_next(L, -2)) {
    lua_pushvalue(L, -2);
    lua_rawget(L, NEW_BYID);
    int kept = lua_rawequal(L, -1, -2);
    lua_pop(L, 1);
    if (!kept) {
      lua_pushvalue(L, -1);
      append(L, grave);
    }
    lua_pop(L, 1);
  }
  lua_pop(L, 2);
  lua_pushvalue(L, NEW_LIST);
  lua_rawseti(L, p, LIST);
  lua_pushvalue(L, NEW_BYID);
  lua_rawseti(L, p, BYID);
  lua_pushvalue(L, NEW_DIRS);
  lua_rawseti(L, p, DIRS);
  return 0;
}

typedef struct {
  int base;
} refresh_t;

static luakit_status_t refresh_one(luakit_t *kit, const found_t *f, void *data) {
  refresh_t *rf = data;
  lua_State *L = kit->L;
  luakit_status_t status = read_metadata(kit, f);
  if (status != LUAKIT_OK) {
    lua_pushnil(L);
  }
  for (int i = 1; i <= NEW_PENDING; i++) {
    lua_pushvalue(L, rf->base + i);
  }
  luakit_status_t added = call_with(kit, l_refresh_add, f, 1 + NEW_PENDING);
  return status != LUAKIT_OK ? status : added;
}

luakit_status_t luakit_plugin_refresh(luakit_t *kit) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 24)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  int base = lua_gettop(L);
  lua_pushcfunction(L, l_refresh_begin);
  int rc = lua_pcall(L, 0, NEW_COUNT, 0);
  if (rc != LUA_OK) {
    return luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  refresh_t rf = {base};
  luakit_status_t last = LUAKIT_OK;
  lua_Integer n = (lua_Integer)lua_rawlen(L, base + NEW_ROOTS);
  for (lua_Integer i = 1; i <= n; i++) {
    lua_rawgeti(L, base + NEW_ROOTS, i);
    const char *root = lua_tostring(L, -1);
    luakit_status_t status = each_plugin_dir(kit, root, refresh_one, &rf);
    lua_pop(L, 1);
    if (status != LUAKIT_OK) {
      last = status;
      if (status == LUAKIT_ERR_MEMORY) {
        lua_settop(L, base);
        return status;
      }
    }
  }
  lua_pushcfunction(L, l_refresh_finish);
  for (int i = 1; i <= NEW_PENDING; i++) {
    lua_pushvalue(L, base + i);
  }
  rc = lua_pcall(L, NEW_PENDING, 0, 0);
  lua_settop(L, base);
  if (rc != LUA_OK) {
    return luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  if (last != LUAKIT_OK) {
    kit->status = last;
  }
  return last;
}

typedef struct {
  const char *id;
  size_t index;
  luakit_plugin_info_t *out;
  int found;
} info_t;

static void fill_info(lua_State *L, int rec, luakit_plugin_info_t *o) {
  o->id = string_field(L, rec, "id");
  o->name = string_field(L, rec, "name");
  o->version = string_field(L, rec, "version");
  o->description = string_field(L, rec, "description");
  o->author = string_field(L, rec, "author");
  o->dir = string_field(L, rec, "dir");
  o->error = string_field(L, rec, "error");
  o->state = (luakit_plugin_state_t)int_field(L, rec, "state");
  o->enabled = bool_field(L, rec, "enabled");
  o->changed = bool_field(L, rec, "changed");
  o->requirements = string_field(L, rec, "requires_text");
  o->luakit = string_field(L, rec, "luakit");
  o->app = string_field(L, rec, "app");
}

static int l_info(lua_State *L) {
  info_t *q = lua_touserdata(L, 1);
  push_plugins(L);
  int p = lua_gettop(L);
  if (q->id) {
    if (!push_record(L, p, q->id)) {
      return 0;
    }
  } else {
    lua_rawgeti(L, p, LIST);
    if (q->index >= lua_rawlen(L, -1) ||
        lua_rawgeti(L, -1, (lua_Integer)q->index + 1) != LUA_TSTRING) {
      return 0;
    }
    if (!push_record(L, p, lua_tostring(L, -1))) {
      return 0;
    }
  }
  fill_info(L, lua_gettop(L), q->out);
  q->found = 1;
  return 0;
}

static luakit_status_t info(luakit_t *kit, info_t *q) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  if (!q->out) {
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, "luakit_plugin: out is NULL");
  }
  if (!lua_checkstack(kit->L, 2)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  lua_pushcfunction(kit->L, l_info);
  lua_pushlightuserdata(kit->L, q);
  int rc = lua_pcall(kit->L, 1, 0, 0);
  if (rc != LUA_OK) {
    return luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  if (!q->found) {
    char msg[128];
    if (q->id) {
      snprintf(msg, sizeof(msg), "no plugin '%.64s'", q->id);
    } else {
      snprintf(msg, sizeof(msg), "no plugin at index %zu", q->index);
    }
    return luakit_internal_fail(kit, LUAKIT_ERR_NOT_FOUND, msg);
  }
  return LUAKIT_OK;
}

size_t luakit_plugin_count(luakit_t *kit) {
  if (!kit || !lua_checkstack(kit->L, 2)) {
    return 0;
  }
  size_t n = 0;
  if (lua_rawgetp(kit->L, LUA_REGISTRYINDEX, &k_key) == LUA_TTABLE) {
    lua_rawgeti(kit->L, -1, LIST);
    n = (size_t)lua_rawlen(kit->L, -1);
    lua_pop(kit->L, 1);
  }
  lua_pop(kit->L, 1);
  return n;
}

luakit_status_t luakit_plugin_at(luakit_t *kit, size_t index, luakit_plugin_info_t *out) {
  info_t q = {NULL, index, out, 0};
  return info(kit, &q);
}

luakit_status_t luakit_plugin_find(luakit_t *kit, const char *id, luakit_plugin_info_t *out) {
  if (kit && !id) {
    luakit_clear_error(kit);
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, "luakit_plugin_find: id is NULL");
  }
  info_t q = {id, 0, out, 0};
  return info(kit, &q);
}

static int l_set_enabled(lua_State *L) {
  const char *id = lua_touserdata(L, 1);
  int enabled = lua_toboolean(L, 2);
  push_plugins(L);
  if (!push_record(L, lua_gettop(L), id)) {
    lua_pushboolean(L, 0);
    return 1;
  }
  lua_pushboolean(L, enabled);
  lua_setfield(L, -2, "enabled");
  lua_pushboolean(L, 1);
  return 1;
}

luakit_status_t luakit_plugin_set_enabled(luakit_t *kit, const char *id, int enabled) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  if (!id) {
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT,
                                "luakit_plugin_set_enabled: id is NULL");
  }
  if (!lua_checkstack(kit->L, 3)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  lua_pushcfunction(kit->L, l_set_enabled);
  lua_pushlightuserdata(kit->L, (void *)id);
  lua_pushboolean(kit->L, enabled);
  int rc = lua_pcall(kit->L, 2, 1, 0);
  if (rc != LUA_OK) {
    return luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  int found = lua_toboolean(kit->L, -1);
  lua_pop(kit->L, 1);
  if (!found) {
    char msg[128];
    snprintf(msg, sizeof(msg), "no plugin '%.64s'", id);
    return luakit_internal_fail(kit, LUAKIT_ERR_NOT_FOUND, msg);
  }
  return LUAKIT_OK;
}

static int l_set_app_version(lua_State *L) {
  const char *version = lua_touserdata(L, 1);
  push_plugins(L);
  if (version) {
    lua_pushstring(L, version);
  } else {
    lua_pushboolean(L, 0);
  }
  lua_rawseti(L, -2, APPVER);
  return 0;
}

luakit_status_t luakit_plugin_set_app_version(luakit_t *kit, const char *version) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  if (version && !luakit_internal_version_valid(version)) {
    char msg[128];
    snprintf(msg, sizeof(msg), "luakit_plugin_set_app_version: invalid version '%.64s'",
             version);
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, msg);
  }
  if (!lua_checkstack(kit->L, 2)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  lua_pushcfunction(kit->L, l_set_app_version);
  lua_pushlightuserdata(kit->L, (void *)version);
  int rc = lua_pcall(kit->L, 1, 0, 0);
  return rc == LUA_OK ? LUAKIT_OK : luakit_internal_fail_top(kit, luakit_internal_status(rc));
}

luakit_status_t luakit_plugin_set_unload_handler(luakit_t *kit, luakit_plugin_fn fn,
                                                 void *data) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  kit->plugin_unload = fn;
  kit->plugin_unload_data = data;
  return LUAKIT_OK;
}

typedef struct {
  result_t *r;
  int p, mark, path, order;
  int retry_failed;
} plan_t;

static int check_versions(lua_State *L, plan_t *pl, int rec, const char *id) {
  const char *c = string_field(L, rec, "luakit");
  if (c && luakit_internal_constraint_check(LUAKIT_VERSION_STRING, c) != 1) {
    pl->r->requirement = 1;
    return refuse(pl->r, LUAKIT_ERR_PLUGIN, "plugin '%.64s' requires LuaKit %.64s, this is %s",
                  id, c, LUAKIT_VERSION_STRING);
  }
  c = string_field(L, rec, "app");
  if (c) {
    lua_rawgeti(L, pl->p, APPVER);
    const char *app = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : NULL;
    lua_pop(L, 1);
    if (!app || luakit_internal_constraint_check(app, c) != 1) {
      pl->r->requirement = 1;
      return refuse(pl->r, LUAKIT_ERR_PLUGIN,
                    "plugin '%.64s' requires application API %.64s, this is %.64s", id, c,
                    app ? app : "undeclared");
    }
  }
  return 1;
}

static int plan(lua_State *L, plan_t *pl, const char *by, const char *want) {
  luaL_checkstack(L, 10, NULL);
  pl->r->requirement = by != NULL;
  int id = lua_gettop(L);
  const char *ids = lua_tostring(L, id);
  lua_rawgeti(L, pl->p, BYID);
  lua_pushvalue(L, id);
  if (lua_rawget(L, -2) != LUA_TTABLE) {
    if (by) {
      return refuse(pl->r, LUAKIT_ERR_NOT_FOUND,
                    "plugin '%.64s' requires '%.64s', which was not found", by, ids);
    }
    return refuse(pl->r, LUAKIT_ERR_NOT_FOUND, "no plugin '%.64s'", ids);
  }
  int rec = lua_gettop(L);
  if (want) {
    const char *v = string_field(L, rec, "version");
    if (!v || luakit_internal_constraint_check(v, want) != 1) {
      return refuse(pl->r, LUAKIT_ERR_PLUGIN,
                    "plugin '%.64s' requires '%.64s' %.64s, which is version %.64s", by, ids,
                    want, v ? v : "unknown");
    }
  }
  lua_pushvalue(L, id);
  lua_rawget(L, pl->mark);
  lua_Integer m = lua_tointeger(L, -1);
  lua_pop(L, 1);
  if (m == 2) {
    lua_settop(L, id - 1);
    return 1;
  }
  if (m == 1) {
    pl->r->requirement = 1;
    luaL_Buffer b;
    luaL_buffinit(L, &b);
    lua_Integer n = (lua_Integer)lua_rawlen(L, pl->path), from = 1;
    for (lua_Integer i = 1; i <= n; i++) {
      lua_rawgeti(L, pl->path, i);
      if (lua_rawequal(L, -1, id)) {
        from = i;
      }
      lua_pop(L, 1);
    }
    for (lua_Integer i = from; i <= n; i++) {
      lua_rawgeti(L, pl->path, i);
      luaL_addvalue(&b);
      luaL_addstring(&b, " -> ");
    }
    luaL_addstring(&b, ids);
    luaL_pushresult(&b);
    return refuse(pl->r, LUAKIT_ERR_PLUGIN, "circular requirement: %.300s",
                  lua_tostring(L, -1));
  }
  lua_Integer state = int_field(L, rec, "state");
  if (state == LUAKIT_PLUGIN_LOADED || bool_field(L, rec, "busy")) {
    lua_settop(L, id - 1);
    return 1;
  }
  if (!bool_field(L, rec, "enabled")) {
    if (by) {
      return refuse(pl->r, LUAKIT_ERR_PLUGIN,
                    "plugin '%.64s' requires '%.64s', which is disabled", by, ids);
    }
    return refuse(pl->r, LUAKIT_ERR_PLUGIN, "plugin '%.64s' is disabled", ids);
  }
  if (state == LUAKIT_PLUGIN_FAILED && !pl->retry_failed && by) {
    return refuse(pl->r, LUAKIT_ERR_PLUGIN,
                  "plugin '%.64s' requires '%.64s', which failed to load", by, ids);
  }
  if (!check_versions(L, pl, rec, ids)) {
    return 0;
  }

  lua_pushvalue(L, id);
  lua_pushinteger(L, 1);
  lua_rawset(L, pl->mark);
  lua_pushvalue(L, id);
  append(L, pl->path);

  lua_getfield(L, rec, "requires");
  int reqs = lua_gettop(L);
  lua_getfield(L, rec, "constraints");
  int cons = lua_gettop(L);
  lua_Integer n = (lua_Integer)lua_rawlen(L, reqs);
  for (lua_Integer i = 1; i <= n; i++) {
    lua_rawgeti(L, reqs, i);
    lua_pushvalue(L, -1);
    lua_rawget(L, cons);
    const char *c = lua_tostring(L, -1);
    lua_pop(L, 1);
    if (!plan(L, pl, ids, c)) {
      return 0;
    }
  }

  lua_pushvalue(L, id);
  lua_pushinteger(L, 2);
  lua_rawset(L, pl->mark);
  lua_pushnil(L);
  lua_rawseti(L, pl->path, (lua_Integer)lua_rawlen(L, pl->path));
  lua_pushvalue(L, id);
  append(L, pl->order);
  lua_settop(L, id - 1);
  return 1;
}

static int l_plan(lua_State *L) {
  result_t *r = lua_touserdata(L, 1);
  const char *id = lua_touserdata(L, 2);
  int retry = lua_toboolean(L, 3);
  lua_settop(L, 0);
  push_plugins(L);
  lua_newtable(L);
  lua_newtable(L);
  lua_newtable(L);
  plan_t pl = {r, 1, 2, 3, 4, retry};
  lua_pushstring(L, id);
  if (!plan(L, &pl, NULL, NULL)) {
    return 0;
  }
  lua_settop(L, 4);
  return 1;
}

static int l_plugin_require(lua_State *L) {
  const char *name = luaL_checkstring(L, 1);
  lua_settop(L, 1);
  if (lua_getfield(L, lua_upvalueindex(3), name) != LUA_TNIL) {
    return 1;
  }
  lua_pop(L, 1);
  const char *dir = lua_tostring(L, lua_upvalueindex(2));
  const char *rel = luaL_gsub(L, name, ".", "/");
  const char *candidates[2];
  candidates[0] = lua_pushfstring(L, "%s/%s.lua", dir, rel);
  candidates[1] = lua_pushfstring(L, "%s/%s/init.lua", dir, rel);
  for (int i = 0; i < 2; i++) {
    if (!is_file(candidates[i])) {
      continue;
    }
    const char *path = candidates[i];
    if (luakit_internal_load_file(L, path) != LUA_OK) {
      return luaL_error(L, "error loading module '%s' from file '%s':\n\t%s", name, path,
                        lua_tostring(L, -1));
    }
    lua_pushvalue(L, lua_upvalueindex(1));
    if (!lua_setupvalue(L, -2, 1)) {
      lua_pop(L, 1);
    }
    lua_pushstring(L, name);
    lua_pushstring(L, path);
    lua_call(L, 2, 1);
    if (lua_isnil(L, -1)) {
      lua_pop(L, 1);
      lua_pushboolean(L, 1);
    }
    lua_pushvalue(L, -1);
    lua_setfield(L, lua_upvalueindex(3), name);
    lua_pushstring(L, path);
    return 2;
  }
  lua_settop(L, 1);
  lua_pushglobaltable(L);
  lua_pushliteral(L, "require");
  if (lua_rawget(L, -2) != LUA_TFUNCTION) {
    return luaL_error(L, "module '%s' not found in the plugin's directory %s", name, dir);
  }
  lua_pushvalue(L, 1);
  lua_call(L, 1, LUA_MULTRET);
  return lua_gettop(L) - 2;
}

static int l_prepare(lua_State *L) {
  const char *id = lua_touserdata(L, 1);
  const int env = 2;
  push_plugins(L);
  push_record(L, 3, id);
  lua_getfield(L, env, "plugin");
  static const char *const k_fields[] = {"id", "name", "version", "dir", NULL};
  for (int i = 0; k_fields[i]; i++) {
    lua_getfield(L, 4, k_fields[i]);
    if (lua_type(L, -1) != LUA_TSTRING) {
      lua_pop(L, 1);
      lua_pushnil(L);
    }
    lua_setfield(L, 5, k_fields[i]);
  }
  lua_setfield(L, 4, "plugin");
  lua_pushvalue(L, env);
  lua_getfield(L, 4, "dir");
  lua_newtable(L);
  lua_pushcclosure(L, l_plugin_require, 3);
  lua_setfield(L, env, "require");
  lua_pushvalue(L, env);
  lua_setfield(L, 4, "env");
  lua_pushboolean(L, 1);
  lua_setfield(L, 4, "busy");
  lua_rawgeti(L, 3, ENVS);
  lua_pushvalue(L, env);
  lua_getfield(L, 4, "id");
  lua_rawset(L, -3);
  lua_getfield(L, 4, "entry");
  return 1;
}

static int l_hook(lua_State *L) {
  const char *id = lua_touserdata(L, 1);
  const char *hook = lua_touserdata(L, 2);
  push_plugins(L);
  push_record(L, lua_gettop(L), id);
  if (lua_getfield(L, -1, "plugin") != LUA_TTABLE) {
    return 0;
  }
  lua_pushstring(L, hook);
  return lua_rawget(L, -2) == LUA_TFUNCTION ? 1 : 0;
}

static luakit_status_t call_hook(luakit_t *kit, const char *id, const char *hook) {
  lua_State *L = kit->L;
  int top = lua_gettop(L);
  lua_pushcfunction(L, l_hook);
  lua_pushlightuserdata(L, (void *)id);
  lua_pushlightuserdata(L, (void *)hook);
  int rc = lua_pcall(L, 2, LUA_MULTRET, 0);
  if (rc != LUA_OK) {
    return luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  if (lua_gettop(L) == top) {
    return LUAKIT_OK;
  }
  rc = luakit_internal_pcall(kit, 0, 0);
  if (rc != LUA_OK) {
    char prefix[128];
    snprintf(prefix, sizeof(prefix), "plugin '%.64s' %s: ", id, hook);
    return luakit_internal_fail_top_prefixed(kit, luakit_internal_status(rc), prefix);
  }
  return LUAKIT_OK;
}

static int l_busy(lua_State *L) {
  const char *id = lua_touserdata(L, 1);
  push_plugins(L);
  if (push_record(L, lua_gettop(L), id)) {
    lua_pushboolean(L, 1);
    lua_setfield(L, -2, "busy");
  }
  return 0;
}

static int l_finish(lua_State *L) {
  const char *id = lua_touserdata(L, 1);
  const char *error = lua_touserdata(L, 2);
  lua_Integer state = lua_tointeger(L, 3);
  lua_settop(L, 0);
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, &k_key) != LUA_TTABLE) {
    return 0;
  }
  lua_rawgeti(L, 1, BYID);
  lua_pushnil(L);
  while (lua_next(L, 2)) {
    lua_getfield(L, -1, "id");
    int same = strcmp(lua_tostring(L, -1), id) == 0;
    lua_pop(L, 1);
    if (same) {
      break;
    }
    lua_pop(L, 1);
  }
  if (lua_gettop(L) < 4) {
    return 0;
  }
  const int idv = 3, rec = 4;
  if (state == LUAKIT_PLUGIN_LOADED) {
    lua_rawgeti(L, 1, LOADED);
    lua_pushvalue(L, idv);
    append(L, -2);
    lua_pop(L, 1);
    lua_getfield(L, rec, "entry");
    push_stamp(L, lua_tostring(L, -1));
    lua_setfield(L, rec, "stamp");
    lua_pop(L, 1);
  } else {
    luakit_internal_event_drop_owner(L, idv);
    luakit_internal_ref_drop_owner(L, idv);
    luakit_internal_task_drop_owner(L, idv);
    lua_rawgeti(L, 1, ENVS);
    lua_getfield(L, rec, "env");
    if (lua_istable(L, -1)) {
      lua_pushnil(L);
      lua_rawset(L, -3);
    } else {
      lua_pop(L, 1);
    }
    lua_pop(L, 1);
    static const char *const k_clear[] = {"env", "plugin", "changed", NULL};
    for (int i = 0; k_clear[i]; i++) {
      lua_pushboolean(L, 0);
      lua_setfield(L, rec, k_clear[i]);
    }
    lua_rawgeti(L, 1, LOADED);
    array_remove(L, lua_gettop(L), idv);
    lua_pop(L, 1);
  }
  lua_pushboolean(L, 0);
  lua_setfield(L, rec, "busy");
  lua_pushinteger(L, state);
  lua_setfield(L, rec, "state");
  lua_pushboolean(L, 0);
  lua_setfield(L, rec, "error");
  if (error) {
    lua_pushstring(L, error);
    lua_setfield(L, rec, "error");
  }
  return 0;
}

static luakit_status_t finish(luakit_t *kit, const char *id, luakit_plugin_state_t state,
                              const char *error) {
  lua_pushcfunction(kit->L, l_finish);
  lua_pushlightuserdata(kit->L, (void *)id);
  lua_pushlightuserdata(kit->L, (void *)error);
  lua_pushinteger(kit->L, state);
  int rc = lua_pcall(kit->L, 3, 0, 0);
  return rc == LUA_OK ? LUAKIT_OK : luakit_internal_fail_top(kit, luakit_internal_status(rc));
}

static void unload_handler(luakit_t *kit, const char *id) {
  if (kit->plugin_unload) {
    kit->plugin_unload(kit, id, kit->plugin_unload_data);
  }
}

static luakit_status_t load_one(luakit_t *kit, const char *id) {
  lua_State *L = kit->L;
  int base = lua_gettop(L);
  int started = 0;
  luakit_status_t status = luakit_internal_push_env(kit, "plugin");
  if (status == LUAKIT_OK) {
    lua_pushcfunction(L, l_prepare);
    lua_pushlightuserdata(L, (void *)id);
    lua_pushvalue(L, base + 1);
    int rc = lua_pcall(L, 2, 1, 0);
    status = rc == LUA_OK ? LUAKIT_OK
                          : luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  if (status == LUAKIT_OK) {
    status = enter(kit, id);
    if (status == LUAKIT_OK) {
      luakit_load_t ld = {NULL, 0, lua_tostring(L, base + 2), LUA_OK};
      lua_pushvalue(L, base + 1);
      started = 1;
      status = luakit_internal_run_in(kit, &ld, 0);
      lua_pop(L, 1);
      if (status == LUAKIT_OK) {
        status = call_hook(kit, id, "init");
      }
      leave(kit);
    }
  }
  if (status == LUAKIT_OK) {
    status = finish(kit, id, LUAKIT_PLUGIN_LOADED, NULL);
  }
  if (status != LUAKIT_OK) {
    luakit_status_t failed = luakit_status(kit);
    if (started) {
      unload_handler(kit, id);
    }
    finish(kit, id, LUAKIT_PLUGIN_FAILED, luakit_error(kit));
    status = failed;
  }
  lua_settop(L, base);
  return status;
}

static luakit_status_t requirement_failed(luakit_t *kit, const char *id, const char *req) {
  char msg[256];
  snprintf(msg, sizeof(msg), "plugin '%.64s' not loaded: required plugin '%.64s' failed", id,
           req);
  finish(kit, id, LUAKIT_PLUGIN_FAILED, msg);
  return luakit_internal_fail(kit, LUAKIT_ERR_PLUGIN, msg);
}

static luakit_status_t load_id(luakit_t *kit, const char *id, int retry_failed) {
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 12)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  result_t r = {LUAKIT_OK, "", 0};
  lua_pushcfunction(L, l_plan);
  lua_pushlightuserdata(L, &r);
  lua_pushlightuserdata(L, (void *)id);
  lua_pushboolean(L, retry_failed);
  int rc = lua_pcall(L, 3, 1, 0);
  if (rc != LUA_OK || r.status != LUAKIT_OK) {
    if (rc == LUA_OK) {
      lua_pop(L, 1);
    }
    if (r.status != LUAKIT_OK && r.requirement) {
      finish(kit, id, LUAKIT_PLUGIN_FAILED, r.message);
    }
    return report(kit, rc, &r);
  }
  luakit_status_t status = LUAKIT_OK;
  lua_Integer n = (lua_Integer)lua_rawlen(L, -1);
  for (lua_Integer i = 1; i <= n && status == LUAKIT_OK; i++) {
    lua_rawgeti(L, -1, i);
    const char *each = lua_tostring(L, -1);
    lua_pop(L, 1);
    status = load_one(kit, each);
    if (status != LUAKIT_OK && strcmp(each, id) != 0) {
      status = requirement_failed(kit, id, each);
    }
  }
  lua_pop(L, 1);
  return status;
}

luakit_status_t luakit_plugin_load(luakit_t *kit, const char *id) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  if (!id) {
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, "luakit_plugin_load: id is NULL");
  }
  return load_id(kit, id, 1);
}

static int l_pending(lua_State *L) {
  push_plugins(L);
  int p = lua_gettop(L);
  lua_newtable(L);
  int out = lua_gettop(L);
  lua_rawgeti(L, p, LIST);
  lua_Integer n = (lua_Integer)lua_rawlen(L, -1);
  for (lua_Integer i = 1; i <= n; i++) {
    lua_rawgeti(L, -1, i);
    push_record(L, p, lua_tostring(L, -1));
    int rec = lua_gettop(L);
    int enabled = bool_field(L, rec, "enabled");
    lua_Integer state = int_field(L, rec, "state");
    if (enabled && state == LUAKIT_PLUGIN_FAILED) {
      lua_pushinteger(L, LUAKIT_PLUGIN_DISCOVERED);
      lua_setfield(L, rec, "state");
    }
    lua_pop(L, 1);
    if (enabled && state != LUAKIT_PLUGIN_LOADED) {
      append(L, out);
    } else {
      lua_pop(L, 1);
    }
  }
  lua_pop(L, 1);
  return 1;
}

static int l_state(lua_State *L) {
  const char *id = lua_touserdata(L, 1);
  push_plugins(L);
  if (!push_record(L, lua_gettop(L), id)) {
    lua_pushinteger(L, -1);
    return 1;
  }
  lua_getfield(L, -1, "state");
  return 1;
}

static int state_of(luakit_t *kit, const char *id) {
  lua_pushcfunction(kit->L, l_state);
  lua_pushlightuserdata(kit->L, (void *)id);
  if (lua_pcall(kit->L, 1, 1, 0) != LUA_OK) {
    lua_pop(kit->L, 1);
    return -1;
  }
  int state = (int)lua_tointeger(kit->L, -1);
  lua_pop(kit->L, 1);
  return state;
}

luakit_status_t luakit_plugin_load_enabled(luakit_t *kit) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 4)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  lua_pushcfunction(L, l_pending);
  int rc = lua_pcall(L, 0, 1, 0);
  if (rc != LUA_OK) {
    return luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  luakit_status_t last = LUAKIT_OK;
  lua_Integer n = (lua_Integer)lua_rawlen(L, -1);
  for (lua_Integer i = 1; i <= n; i++) {
    lua_rawgeti(L, -1, i);
    const char *id = lua_tostring(L, -1);
    lua_pop(L, 1);
    int state = state_of(kit, id);
    if (state == LUAKIT_PLUGIN_LOADED || state == LUAKIT_PLUGIN_FAILED) {
      continue;
    }
    luakit_status_t status = load_id(kit, id, 0);
    if (status != LUAKIT_OK) {
      last = status;
    }
  }
  lua_pop(L, 1);
  if (last != LUAKIT_OK) {
    kit->status = last;
  }
  return last;
}

static int l_can_unload(lua_State *L) {
  result_t *r = lua_touserdata(L, 1);
  const char *id = lua_touserdata(L, 2);
  push_plugins(L);
  if (!push_record(L, 3, id)) {
    return refuse(r, LUAKIT_ERR_NOT_FOUND, "no plugin '%.64s'", id);
  }
  int rec = lua_gettop(L);
  if (int_field(L, rec, "state") != LUAKIT_PLUGIN_LOADED || bool_field(L, rec, "busy")) {
    lua_pushboolean(L, 0);
    return 1;
  }
  lua_rawgeti(L, 3, LOADED);
  int loaded = lua_gettop(L);
  lua_Integer n = (lua_Integer)lua_rawlen(L, loaded);
  for (lua_Integer i = 1; i <= n; i++) {
    lua_rawgeti(L, loaded, i);
    const char *other = lua_tostring(L, -1);
    push_record(L, 3, other);
    lua_getfield(L, -1, "requires");
    lua_Integer m = (lua_Integer)lua_rawlen(L, -1);
    for (lua_Integer j = 1; j <= m; j++) {
      lua_rawgeti(L, -1, j);
      if (strcmp(lua_tostring(L, -1), id) == 0) {
        return refuse(r, LUAKIT_ERR_PLUGIN,
                      "plugin '%.64s' is required by '%.64s'; unload that first", id, other);
      }
      lua_pop(L, 1);
    }
    lua_pop(L, 3);
  }
  lua_pushboolean(L, 1);
  return 1;
}

static luakit_status_t unload_id(luakit_t *kit, const char *id) {
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 8)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  result_t r = {LUAKIT_OK, "", 0};
  lua_pushcfunction(L, l_can_unload);
  lua_pushlightuserdata(L, &r);
  lua_pushlightuserdata(L, (void *)id);
  int rc = lua_pcall(L, 2, 1, 0);
  if (rc != LUA_OK || r.status != LUAKIT_OK) {
    if (rc == LUA_OK) {
      lua_pop(L, 1);
    }
    return report(kit, rc, &r);
  }
  int loaded = lua_toboolean(L, -1);
  lua_pop(L, 1);
  if (!loaded) {
    return LUAKIT_OK;
  }
  lua_pushcfunction(L, l_busy);
  lua_pushlightuserdata(L, (void *)id);
  if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
    return luakit_internal_fail_top(kit, LUAKIT_ERR_MEMORY);
  }
  if (enter(kit, id) == LUAKIT_OK) {
    call_hook(kit, id, "shutdown");
    leave(kit);
  }
  unload_handler(kit, id);
  if (finish(kit, id, LUAKIT_PLUGIN_DISCOVERED, NULL) != LUAKIT_OK) {
    return finish(kit, id, LUAKIT_PLUGIN_DISCOVERED, NULL);
  }
  return LUAKIT_OK;
}

luakit_status_t luakit_plugin_unload(luakit_t *kit, const char *id) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  if (!id) {
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, "luakit_plugin_unload: id is NULL");
  }
  return unload_id(kit, id);
}

luakit_status_t luakit_plugin_unload_all(luakit_t *kit) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 4)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  for (;;) {
    if (lua_rawgetp(L, LUA_REGISTRYINDEX, &k_key) != LUA_TTABLE) {
      lua_pop(L, 1);
      return LUAKIT_OK;
    }
    lua_rawgeti(L, -1, LOADED);
    lua_Integer n = (lua_Integer)lua_rawlen(L, -1);
    if (n == 0) {
      lua_pop(L, 2);
      return LUAKIT_OK;
    }
    lua_rawgeti(L, -1, n);
    luakit_status_t status = unload_id(kit, lua_tostring(L, -1));
    lua_Integer after = (lua_Integer)lua_rawlen(L, -2);
    lua_pop(L, 3);
    if (after >= n) {
      return status != LUAKIT_OK ? status : LUAKIT_ERR_PLUGIN;
    }
  }
}

static const char *const k_state_names[] = {"discovered", "loaded", "failed"};

int luakit_lua_plugin_list(lua_State *L) {
  lua_settop(L, 0);
  push_plugins(L);
  lua_newtable(L);
  lua_rawgeti(L, 1, LIST);
  lua_Integer n = (lua_Integer)lua_rawlen(L, 3);
  for (lua_Integer i = 1; i <= n; i++) {
    lua_rawgeti(L, 3, i);
    if (!push_record(L, 1, lua_tostring(L, -1))) {
      lua_pop(L, 2);
      continue;
    }
    int rec = lua_gettop(L);
    luakit_plugin_info_t info;
    fill_info(L, rec, &info);
    lua_createtable(L, 0, 11);
    static const char *const k_strings[] = {"id",     "name",  "version",  "description",
                                            "author", "dir",   "error",    "requires",
                                            "luakit", "app",   NULL};
    const char *values[] = {info.id,     info.name,  info.version,  info.description,
                            info.author, info.dir,   info.error,    info.requirements,
                            info.luakit, info.app};
    for (int k = 0; k_strings[k]; k++) {
      if (values[k]) {
        lua_pushstring(L, values[k]);
        lua_setfield(L, -2, k_strings[k]);
      }
    }
    lua_pushboolean(L, info.enabled);
    lua_setfield(L, -2, "enabled");
    lua_pushboolean(L, info.state == LUAKIT_PLUGIN_LOADED);
    lua_setfield(L, -2, "loaded");
    lua_pushboolean(L, info.changed);
    lua_setfield(L, -2, "changed");
    lua_pushstring(L, k_state_names[info.state]);
    lua_setfield(L, -2, "state");
    lua_rawseti(L, 2, (lua_Integer)lua_rawlen(L, 2) + 1);
    lua_pop(L, 2);
  }
  lua_settop(L, 2);
  return 1;
}

static int set_enabled_from_lua(lua_State *L, int enabled) {
  const char *id = luaL_checkstring(L, 1);
  lua_settop(L, 1);
  push_plugins(L);
  if (!push_record(L, 2, id)) {
    return luaL_error(L, "no plugin '%s'", id);
  }
  lua_pushboolean(L, enabled);
  lua_setfield(L, -2, "enabled");
  return 0;
}

int luakit_lua_plugin_enable(lua_State *L) {
  return set_enabled_from_lua(L, 1);
}

int luakit_lua_plugin_disable(lua_State *L) {
  return set_enabled_from_lua(L, 0);
}

static int l_inspect(lua_State *L) {
  result_t *r = lua_touserdata(L, 1);
  const found_t *f = lua_touserdata(L, 2);
  const int meta = 3;
  luakit_plugin_info_t *out = lua_touserdata(L, 4);
  push_plugins(L);
  int p = lua_gettop(L);
  if (!build_record(L, meta, f, r)) {
    return 0;
  }
  int rec = lua_gettop(L);
  lua_pushvalue(L, rec);
  lua_rawseti(L, p, INSPECT);
  const char *id = string_field(L, rec, "id");
  result_t why = {LUAKIT_OK, "", 0};
  const char *c = string_field(L, rec, "luakit");
  if (c && luakit_internal_constraint_check(LUAKIT_VERSION_STRING, c) != 1) {
    refuse(&why, LUAKIT_ERR_PLUGIN, "plugin '%.64s' requires LuaKit %.64s, this is %s", id, c,
           LUAKIT_VERSION_STRING);
  }
  c = string_field(L, rec, "app");
  if (c && why.status == LUAKIT_OK) {
    lua_rawgeti(L, p, APPVER);
    const char *app = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : NULL;
    lua_pop(L, 1);
    if (!app || luakit_internal_constraint_check(app, c) != 1) {
      refuse(&why, LUAKIT_ERR_PLUGIN,
             "plugin '%.64s' requires application API %.64s, this is %.64s", id, c,
             app ? app : "undeclared");
    }
  }
  if (why.status == LUAKIT_OK && push_record(L, p, id)) {
    lua_getfield(L, -1, "key");
    if (strcmp(lua_tostring(L, -1), f->key) != 0) {
      lua_getfield(L, -2, "dir");
      refuse(&why, LUAKIT_ERR_EXISTS, "plugin id '%.64s' is already used by %.256s", id,
             lua_tostring(L, -1));
      lua_pop(L, 1);
    }
    lua_pop(L, 1);
  }
  lua_settop(L, rec);
  lua_getfield(L, rec, "requires");
  lua_getfield(L, rec, "constraints");
  lua_Integer n = (lua_Integer)lua_rawlen(L, rec + 1);
  for (lua_Integer i = 1; i <= n && why.status == LUAKIT_OK; i++) {
    lua_rawgeti(L, rec + 1, i);
    const char *dep = lua_tostring(L, -1);
    lua_pushvalue(L, -1);
    lua_rawget(L, rec + 2);
    const char *want = lua_tostring(L, -1);
    if (!push_record(L, p, dep)) {
      refuse(&why, LUAKIT_ERR_NOT_FOUND, "plugin '%.64s' requires '%.64s', which was not found",
             id, dep);
    } else {
      const char *v = string_field(L, lua_gettop(L), "version");
      if (want && (!v || luakit_internal_constraint_check(v, want) != 1)) {
        refuse(&why, LUAKIT_ERR_PLUGIN,
               "plugin '%.64s' requires '%.64s' %.64s, which is version %.64s", id, dep, want,
               v ? v : "unknown");
      }
    }
    lua_settop(L, rec + 2);
  }
  if (why.status != LUAKIT_OK) {
    lua_pushstring(L, why.message);
    lua_setfield(L, rec, "error");
    *r = why;
  }
  fill_info(L, rec, out);
  return 0;
}

static const char *base_name(const char *path) {
  const char *b = path;
  for (const char *s = path; *s; s++) {
    if (*s == '/' || *s == '\\') {
      b = s + 1;
    }
  }
  return b;
}

luakit_status_t luakit_plugin_inspect(luakit_t *kit, const char *path,
                                      luakit_plugin_info_t *out) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  if (!path || !out) {
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT,
                                "luakit_plugin_inspect: path or out is NULL");
  }
  char dir[4096], meta[4096 + 32], id[256];
  size_t len = strlen(path);
  while (len > 1 && (path[len - 1] == '/' || path[len - 1] == '\\')) {
    len--;
  }
  if (len >= sizeof(dir) - 16) {
    return luakit_internal_fail(kit, LUAKIT_ERR_FILE, "plugin path too long");
  }
  memcpy(dir, path, len);
  dir[len] = '\0';
  found_t f;
  snprintf(meta, sizeof(meta), "%s/plugin.lua", dir);
  const char *name = base_name(dir);
  size_t nlen = strlen(name);
  if (is_file(meta)) {
    f = (found_t){dir, dir, meta, meta, NULL, NULL};
  } else if (snprintf(meta, sizeof(meta), "%s/init.lua", dir) > 0 && is_file(meta) &&
             nlen < sizeof(id)) {
    memcpy(id, name, nlen + 1);
    f = (found_t){dir, dir, NULL, meta, id, "init.lua"};
  } else if (nlen > 4 && strcmp(name + nlen - 4, ".lua") == 0 && is_file(dir) &&
             nlen - 4 < sizeof(id)) {
    memcpy(id, name, nlen - 4);
    id[nlen - 4] = '\0';
    snprintf(meta, sizeof(meta), "%.*s", (int)(name - dir > 0 ? name - dir - 1 : 1),
             name - dir > 0 ? dir : ".");
    f = (found_t){dir, meta, NULL, dir, id, name};
  } else {
    char msg[256];
    snprintf(msg, sizeof(msg), "not a plugin: %.200s", dir);
    return luakit_internal_fail(kit, LUAKIT_ERR_NOT_FOUND, msg);
  }
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 12)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  luakit_status_t status = read_metadata(kit, &f);
  if (status != LUAKIT_OK) {
    return status;
  }
  memset(out, 0, sizeof(*out));
  lua_pushlightuserdata(L, out);
  return call_with(kit, l_inspect, &f, 2);
}
