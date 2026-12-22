/* SPDX-License-Identifier: BSD-2-Clause */
#include "internal.h"

#include <stdio.h>
#include <string.h>

#include <lauxlib.h>

#include "luakit/events.h"
#include "luakit/theme.h"

static const char k_key = 0;
static const char k_active = 0;
static const char k_base = 0;

static int is_list(lua_State *L, int t) {
  int list = lua_rawgeti(L, t, 1) != LUA_TNIL;
  lua_pop(L, 1);
  return list;
}

static void merge(lua_State *L, int base, int over, int depth) {
  if (depth > 100) {
    luaL_error(L, "theme nested too deeply to merge (does it contain a cycle?)");
  }
  luaL_checkstack(L, 8, NULL);
  lua_newtable(L);
  int dst = lua_gettop(L);
  lua_pushnil(L);
  while (lua_next(L, over)) {
    lua_pushvalue(L, -2);
    lua_insert(L, -2);
    lua_rawset(L, dst);
  }
  lua_pushnil(L);
  while (lua_next(L, base)) {
    int k = lua_gettop(L) - 1, v = k + 1;
    lua_pushvalue(L, k);
    int t = lua_rawget(L, dst);
    if (t == LUA_TNIL) {
      lua_pop(L, 1);
      lua_pushvalue(L, k);
      lua_pushvalue(L, v);
      lua_rawset(L, dst);
    } else if (t == LUA_TTABLE && lua_istable(L, v) && !is_list(L, -1)) {
      merge(L, v, lua_gettop(L), depth + 1);
      lua_pushvalue(L, k);
      lua_insert(L, -2);
      lua_rawset(L, dst);
      lua_pop(L, 1);
    } else {
      lua_pop(L, 1);
    }
    lua_pop(L, 1);
  }
}

static int l_apply(lua_State *L) {
  const void *which = lua_touserdata(L, 1);
  const void *other = which == &k_active ? (const void *)&k_base : (const void *)&k_active;
  lua_settop(L, 2);
  static const void *const k_slots[] = {&k_key, &k_active, &k_base};
  for (int i = 0; i < 3; i++) {
    if (lua_rawgetp(L, LUA_REGISTRYINDEX, k_slots[i]) == LUA_TNIL) {
      lua_pushboolean(L, 0);
      lua_rawsetp(L, LUA_REGISTRYINDEX, k_slots[i]);
    }
    lua_pop(L, 1);
  }
  lua_pushboolean(L, lua_rawgetp(L, LUA_REGISTRYINDEX, which) == LUA_TTABLE);
  lua_remove(L, 3);
  lua_rawgetp(L, LUA_REGISTRYINDEX, other);
  int mine = 2, theirs = 4;
  int has_mine = lua_istable(L, mine), has_theirs = lua_istable(L, theirs);
  if (has_mine && has_theirs) {
    if (which == &k_active) {
      merge(L, theirs, mine, 0);
    } else {
      merge(L, mine, theirs, 0);
    }
  } else if (has_mine) {
    lua_pushvalue(L, mine);
  } else if (has_theirs) {
    lua_pushvalue(L, theirs);
  } else {
    lua_pushboolean(L, 0);
  }
  lua_rawsetp(L, LUA_REGISTRYINDEX, &k_key);
  if (has_mine) {
    lua_pushvalue(L, mine);
  } else {
    lua_pushboolean(L, 0);
  }
  lua_rawsetp(L, LUA_REGISTRYINDEX, which);
  lua_pushvalue(L, 3);
  return 1;
}

static int l_name(lua_State *L) {
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, &k_key) != LUA_TTABLE) {
    lua_pushnil(L);
    return 1;
  }
  lua_pushliteral(L, "name");
  if (lua_rawget(L, -2) != LUA_TSTRING) {
    lua_pushnil(L);
  }
  return 1;
}

static void notify(luakit_t *kit) {
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 2)) {
    luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
    return;
  }
  lua_pushcfunction(L, l_name);
  if (lua_pcall(L, 0, 1, 0) != LUA_OK) {
    luakit_internal_fail_top(kit, LUAKIT_ERR_MEMORY);
    return;
  }
  luakit_value_t arg = lua_type(L, -1) == LUA_TSTRING
                           ? luakit_value_string(lua_tostring(L, -1))
                           : luakit_value_nil();
  luakit_event_emit(kit, LUAKIT_THEME_EVENT, &arg, 1);
  lua_pop(L, 1);
}

static luakit_status_t apply(luakit_t *kit, const void *which, int clear) {
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 4)) {
    if (!clear) {
      lua_pop(L, 1);
    }
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  if (clear) {
    lua_pushnil(L);
  }
  lua_pushcfunction(L, l_apply);
  lua_insert(L, -2);
  lua_pushlightuserdata(L, (void *)which);
  lua_insert(L, -2);
  int rc = lua_pcall(L, 2, 1, 0);
  if (rc != LUA_OK) {
    return luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  int before = lua_toboolean(L, -1);
  lua_pop(L, 1);
  if (!clear || before) {
    notify(kit);
  }
  return LUAKIT_OK;
}

#define CHAIN_MAX 32

static int l_base(lua_State *L) {
  lua_pushliteral(L, "base");
  lua_rawget(L, 1);
  return 1;
}

static int l_flatten(lua_State *L) {
  int n = lua_gettop(L);
  lua_pushvalue(L, n);
  for (int i = n - 1; i >= 1; i--) {
    merge(L, lua_gettop(L), i, 0);
    lua_remove(L, -2);
  }
  return 1;
}

static luakit_status_t chain(luakit_t *kit, const char *label) {
  lua_State *L = kit->L;
  int first = lua_gettop(L);
  char names[CHAIN_MAX][128];
  char msg[CHAIN_MAX * 130 + 128];
  int depth = 0;
  for (;;) {
    if (!lua_checkstack(L, 4)) {
      lua_settop(L, first - 1);
      return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
    }
    lua_pushcfunction(L, l_base);
    lua_pushvalue(L, -2);
    int rc = lua_pcall(L, 1, 1, 0);
    if (rc != LUA_OK) {
      luakit_status_t status = luakit_internal_fail_top(kit, luakit_internal_status(rc));
      lua_settop(L, first - 1);
      return status;
    }
    int t = lua_type(L, -1);
    if (t == LUA_TNIL) {
      lua_pop(L, 1);
      break;
    }
    if (t != LUA_TSTRING) {
      snprintf(msg, sizeof(msg), "%.128s: theme 'base' is a %s value, expected a string",
               depth ? names[depth - 1] : label, lua_typename(L, t));
      lua_settop(L, first - 1);
      return luakit_internal_fail(kit, LUAKIT_ERR_TYPE, msg);
    }
    size_t len;
    const char *name = lua_tolstring(L, -1, &len);
    int seen = -1;
    for (int i = 0; i < depth; i++) {
      if (strcmp(names[i], name) == 0) {
        seen = i;
      }
    }
    if (seen >= 0 || depth == CHAIN_MAX || len >= sizeof(names[0])) {
      if (len >= sizeof(names[0])) {
        snprintf(msg, sizeof(msg), "theme base name too long: '%.64s...'", name);
      } else {
        int n = snprintf(msg, sizeof(msg), "%s", seen >= 0 ? "theme base chain has a cycle: "
                                                           : "theme base chain is too long: ");
        for (int i = seen >= 0 ? seen : 0; i < depth; i++) {
          n += snprintf(msg + n, sizeof(msg) - (size_t)n, "%s -> ", names[i]);
        }
        snprintf(msg + n, sizeof(msg) - (size_t)n, "%s", name);
      }
      lua_settop(L, first - 1);
      return luakit_internal_fail(kit, seen >= 0 || depth == CHAIN_MAX ? LUAKIT_ERR_RUNTIME
                                                                        : LUAKIT_ERR_ARGUMENT,
                                  msg);
    }
    memcpy(names[depth++], name, len + 1);
    lua_pop(L, 1);
    char path[4096];
    path[0] = '\0';
    if (!kit->theme_resolve(kit, names[depth - 1], path, sizeof(path), kit->theme_resolve_data) ||
        !path[0]) {
      snprintf(msg, sizeof(msg), "theme base '%s' not found", names[depth - 1]);
      lua_settop(L, first - 1);
      return luakit_internal_fail(kit, LUAKIT_ERR_NOT_FOUND, msg);
    }
    path[sizeof(path) - 1] = '\0';
    luakit_load_t ld = {NULL, 0, path, LUA_OK};
    luakit_status_t status = luakit_internal_load_table(kit, &ld, NULL, NULL);
    if (status != LUAKIT_OK) {
      lua_settop(L, first - 1);
      return status;
    }
  }
  if (depth == 0) {
    return LUAKIT_OK;
  }
  lua_pushcfunction(L, l_flatten);
  lua_insert(L, first);
  int rc = lua_pcall(L, depth + 1, 1, 0);
  if (rc != LUA_OK) {
    luakit_status_t status = luakit_internal_fail_top(kit, luakit_internal_status(rc));
    lua_settop(L, first - 1);
    return status;
  }
  return LUAKIT_OK;
}

static luakit_status_t load(luakit_t *kit, luakit_load_t *ld, const void *which) {
  luakit_status_t status = luakit_internal_load_table(kit, ld, NULL, NULL);
  if (status != LUAKIT_OK) {
    return status;
  }
  if (kit->theme_resolve) {
    status = chain(kit, ld->code ? (ld->name ? ld->name : "=theme") : ld->name);
    if (status != LUAKIT_OK) {
      return status;
    }
  }
  return apply(kit, which, 0);
}

void luakit_theme_set_resolver(luakit_t *kit, luakit_theme_resolve_fn fn, void *data) {
  if (kit) {
    kit->theme_resolve = fn;
    kit->theme_resolve_data = fn ? data : NULL;
  }
}

static luakit_status_t load_file(luakit_t *kit, const char *path, const void *which,
                                 const char *api) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  if (!path) {
    char msg[96];
    snprintf(msg, sizeof(msg), "%s: path is NULL", api);
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, msg);
  }
  luakit_load_t ld = {NULL, 0, path, LUA_OK};
  return load(kit, &ld, which);
}

static luakit_status_t load_string(luakit_t *kit, const char *code, const char *chunk,
                                   const void *which, const char *api) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  if (!code) {
    char msg[96];
    snprintf(msg, sizeof(msg), "%s: code is NULL", api);
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, msg);
  }
  luakit_load_t ld = {code, strlen(code), chunk ? chunk : "=theme", LUA_OK};
  return load(kit, &ld, which);
}

static luakit_status_t clear(luakit_t *kit, const void *which) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  return apply(kit, which, 1);
}

luakit_status_t luakit_theme_load(luakit_t *kit, const char *path) {
  return load_file(kit, path, &k_active, "luakit_theme_load");
}

luakit_status_t luakit_theme_load_string(luakit_t *kit, const char *code, const char *chunk) {
  return load_string(kit, code, chunk, &k_active, "luakit_theme_load_string");
}

luakit_status_t luakit_theme_clear(luakit_t *kit) {
  return clear(kit, &k_active);
}

luakit_status_t luakit_theme_load_base(luakit_t *kit, const char *path) {
  return load_file(kit, path, &k_base, "luakit_theme_load_base");
}

luakit_status_t luakit_theme_load_base_string(luakit_t *kit, const char *code,
                                              const char *chunk) {
  return load_string(kit, code, chunk, &k_base, "luakit_theme_load_base_string");
}

luakit_status_t luakit_theme_clear_base(luakit_t *kit) {
  return clear(kit, &k_base);
}

int luakit_theme_loaded(const luakit_t *kit) {
  if (!kit || !lua_checkstack(kit->L, 1)) {
    return 0;
  }
  int loaded = lua_rawgetp(kit->L, LUA_REGISTRYINDEX, &k_key) == LUA_TTABLE;
  lua_pop(kit->L, 1);
  return loaded;
}

static int hex(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  return -1;
}

luakit_status_t luakit_color_parse(const char *text, luakit_color_t *out) {
  if (!text || !out || text[0] != '#') {
    return LUAKIT_ERR_ARGUMENT;
  }
  size_t n = 0;
  int d[8];
  for (const char *p = text + 1; *p; p++) {
    if (n == 8 || (d[n] = hex(*p)) < 0) {
      return LUAKIT_ERR_ARGUMENT;
    }
    n++;
  }
  unsigned char c[4] = {0, 0, 0, 255};
  if (n == 3 || n == 4) {
    for (size_t i = 0; i < n; i++) {
      c[i] = (unsigned char)(d[i] * 17);
    }
  } else if (n == 6 || n == 8) {
    for (size_t i = 0; i < n / 2; i++) {
      c[i] = (unsigned char)(d[2 * i] * 16 + d[2 * i + 1]);
    }
  } else {
    return LUAKIT_ERR_ARGUMENT;
  }
  out->r = c[0];
  out->g = c[1];
  out->b = c[2];
  out->a = c[3];
  return LUAKIT_OK;
}

luakit_status_t luakit_theme_lookup_color(luakit_t *kit, const char *path, luakit_color_t *out) {
  const char *text;
  if (kit && !out) {
    luakit_clear_error(kit);
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, "theme lookup: out is NULL");
  }
  luakit_status_t status = luakit_theme_lookup_string(kit, path, &text);
  if (status != LUAKIT_OK) {
    return status;
  }
  if (luakit_color_parse(text, out) != LUAKIT_OK) {
    char msg[256];
    snprintf(msg, sizeof(msg),
             "theme '%.96s' is not a color: '%.32s' (expected #RGB, #RGBA, #RRGGBB or "
             "#RRGGBBAA)",
             path, text);
    return luakit_internal_fail(kit, LUAKIT_ERR_TYPE, msg);
  }
  return LUAKIT_OK;
}

luakit_color_t luakit_theme_get_color(luakit_t *kit, const char *path, luakit_color_t fallback) {
  luakit_color_t c;
  return luakit_theme_lookup_color(kit, path, &c) == LUAKIT_OK ? c : fallback;
}

luakit_status_t luakit_theme_lookup_string(luakit_t *kit, const char *path, const char **out) {
  return luakit_internal_lookup(kit, &k_key, "theme", path, LUAKIT_WANT_STRING, out);
}

luakit_status_t luakit_theme_lookup_integer(luakit_t *kit, const char *path, long long *out) {
  return luakit_internal_lookup(kit, &k_key, "theme", path, LUAKIT_WANT_INTEGER, out);
}

luakit_status_t luakit_theme_lookup_number(luakit_t *kit, const char *path, double *out) {
  return luakit_internal_lookup(kit, &k_key, "theme", path, LUAKIT_WANT_NUMBER, out);
}

luakit_status_t luakit_theme_lookup_boolean(luakit_t *kit, const char *path, int *out) {
  return luakit_internal_lookup(kit, &k_key, "theme", path, LUAKIT_WANT_BOOLEAN, out);
}

const char *luakit_theme_get_string(luakit_t *kit, const char *path, const char *fallback) {
  const char *v;
  return luakit_theme_lookup_string(kit, path, &v) == LUAKIT_OK ? v : fallback;
}

long long luakit_theme_get_integer(luakit_t *kit, const char *path, long long fallback) {
  long long v;
  return luakit_theme_lookup_integer(kit, path, &v) == LUAKIT_OK ? v : fallback;
}

double luakit_theme_get_number(luakit_t *kit, const char *path, double fallback) {
  double v;
  return luakit_theme_lookup_number(kit, path, &v) == LUAKIT_OK ? v : fallback;
}

int luakit_theme_get_boolean(luakit_t *kit, const char *path, int fallback) {
  int v;
  return luakit_theme_lookup_boolean(kit, path, &v) == LUAKIT_OK ? v : fallback;
}

luakit_status_t luakit_theme_push_table(luakit_t *kit, const char *path) {
  return luakit_internal_lookup(kit, &k_key, "theme", path, LUAKIT_WANT_TABLE,
                                (void *)&k_key);
}

int luakit_lua_theme_get(lua_State *L) {
  return luakit_internal_lua_get(L, &k_key, "theme");
}
