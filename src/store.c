/* SPDX-License-Identifier: BSD-2-Clause */
#include "internal.h"

#include <stdio.h>
#include <string.h>

#include <lauxlib.h>

static int l_env(lua_State *L) {
  const char *seed = lua_touserdata(L, 1);
  lua_createtable(L, 0, 1);
  if (seed) {
    lua_newtable(L);
    lua_setfield(L, -2, seed);
  }
  lua_createtable(L, 0, 1);
  lua_pushglobaltable(L);
  lua_setfield(L, -2, "__index");
  lua_setmetatable(L, -2);
  return 1;
}

luakit_status_t luakit_internal_push_env(luakit_t *kit, const char *seed) {
  lua_State *L = kit->L;
  if (!lua_checkstack(kit->L, 2)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  lua_pushcfunction(L, l_env);
  lua_pushlightuserdata(L, (void *)seed);
  int rc = lua_pcall(L, 1, 1, 0);
  if (rc != LUA_OK) {
    return luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  return LUAKIT_OK;
}

luakit_status_t luakit_internal_run_in(luakit_t *kit, luakit_load_t *ld, int nresults) {
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 4 + nresults)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  luakit_status_t status = luakit_internal_load(kit, ld);
  if (status != LUAKIT_OK) {
    return status;
  }
  lua_pushvalue(L, -2);
  if (!lua_setupvalue(L, -2, 1)) {
    lua_pop(L, 1);
  }
  int rc = luakit_internal_pcall(kit, 0, nresults);
  if (rc != LUA_OK) {
    return luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  return LUAKIT_OK;
}

typedef struct {
  const char *seed;
  const void *key;
  const char *type;
  int returned;
} commit_t;

static int l_commit(lua_State *L) {
  commit_t *c = lua_touserdata(L, 1);
  int t;
  if (c->seed && lua_isnil(L, 3)) {
    lua_pushstring(L, c->seed);
    t = lua_rawget(L, 2);
  } else {
    c->returned = 1;
    lua_pushvalue(L, 3);
    t = lua_type(L, -1);
  }
  if (t != LUA_TTABLE) {
    c->type = lua_typename(L, t);
    return 0;
  }
  if (c->key) {
    lua_rawsetp(L, LUA_REGISTRYINDEX, c->key);
    return 0;
  }
  return 1;
}

static const char *chunk_label(const char *name) {
  return (name[0] == '=' || name[0] == '@') ? name + 1 : name;
}

luakit_status_t luakit_internal_load_table(luakit_t *kit, luakit_load_t *ld, const void *key,
                                           const char *seed) {
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 6)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  int base = lua_gettop(L);
  luakit_status_t status = luakit_internal_push_env(kit, seed);
  if (status != LUAKIT_OK) {
    return status;
  }
  status = luakit_internal_run_in(kit, ld, 1);
  if (status != LUAKIT_OK) {
    lua_settop(L, base);
    return status;
  }
  commit_t c = {seed, key, NULL, 0};
  lua_pushcfunction(L, l_commit);
  lua_pushlightuserdata(L, &c);
  lua_pushvalue(L, base + 1);
  lua_pushvalue(L, base + 2);
  int rc = lua_pcall(L, 3, key ? 0 : 1, 0);
  if (rc != LUA_OK) {
    status = luakit_internal_fail_top(kit, luakit_internal_status(rc));
    lua_settop(L, base);
    return status;
  }
  if (c.type) {
    char msg[256];
    if (!c.returned) {
      snprintf(msg, sizeof(msg), "%.128s: %s is a %s value, expected a table",
               chunk_label(ld->name), seed, c.type);
    } else {
      snprintf(msg, sizeof(msg), "%.128s: returned a %s value, expected a table",
               chunk_label(ld->name), c.type);
    }
    lua_settop(L, base);
    return luakit_internal_fail(kit, LUAKIT_ERR_TYPE, msg);
  }
  if (!key) {
    lua_replace(L, base + 1);
  }
  lua_settop(L, base + (key ? 0 : 1));
  return LUAKIT_OK;
}

static int l_drop(lua_State *L) {
  lua_pushnil(L);
  lua_rawsetp(L, LUA_REGISTRYINDEX, lua_touserdata(L, 1));
  return 0;
}

luakit_status_t luakit_internal_drop_table(luakit_t *kit, const void *key) {
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 2)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  lua_pushcfunction(L, l_drop);
  lua_pushlightuserdata(L, (void *)key);
  int rc = lua_pcall(L, 1, 0, 0);
  if (rc != LUA_OK) {
    return luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  return LUAKIT_OK;
}

typedef struct {
  const char *path;
  const char *type;
  size_t at;
} find_t;

static int is_path(const char *path) {
  if (!path || !*path || path[0] == '.') {
    return 0;
  }
  size_t n = strlen(path);
  return path[n - 1] != '.' && !strstr(path, "..");
}

static void step(lua_State *L, const char *key, size_t n) {
  lua_pushlstring(L, key, n);
  lua_rawget(L, -2);
  lua_remove(L, -2);
}

static void walk(lua_State *L, find_t *f) {
  for (const char *key = f->path;;) {
    int t = lua_type(L, -1);
    if (t == LUA_TNIL) {
      return;
    }
    if (t != LUA_TTABLE) {
      f->type = lua_typename(L, t);
      f->at = (size_t)(key - f->path) - 1;
      lua_pop(L, 1);
      lua_pushnil(L);
      return;
    }
    const char *dot = strchr(key, '.');
    step(L, key, dot ? (size_t)(dot - key) : strlen(key));
    if (!dot) {
      return;
    }
    key = dot + 1;
  }
}

static int l_find(lua_State *L) {
  find_t *f = lua_touserdata(L, 1);
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, lua_touserdata(L, 2)) != LUA_TTABLE) {
    lua_pop(L, 1);
    lua_pushnil(L);
  }
  walk(L, f);
  return 1;
}

static void blocked_message(char *msg, size_t size, const char *what, const find_t *f) {
  snprintf(msg, size, "%s '%.128s': '%.*s' is a %s value, expected a table", what, f->path,
           (int)(f->at < 64 ? f->at : 64), f->path, f->type);
}

static luakit_status_t find(luakit_t *kit, const void *key, const char *what, const char *path,
                            const void *out) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  char msg[256];
  if (!is_path(path)) {
    snprintf(msg, sizeof(msg), "invalid %s path '%.64s'", what, path ? path : "(null)");
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, msg);
  }
  if (!out) {
    snprintf(msg, sizeof(msg), "%s lookup: out is NULL", what);
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, msg);
  }
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 3)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  find_t f = {path, NULL, 0};
  lua_pushcfunction(L, l_find);
  lua_pushlightuserdata(L, &f);
  lua_pushlightuserdata(L, (void *)key);
  int rc = lua_pcall(L, 2, 1, 0);
  if (rc != LUA_OK) {
    return luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  if (f.type) {
    lua_pop(L, 1);
    blocked_message(msg, sizeof(msg), what, &f);
    return luakit_internal_fail(kit, LUAKIT_ERR_TYPE, msg);
  }
  if (lua_isnil(L, -1)) {
    lua_pop(L, 1);
    kit->status = LUAKIT_ERR_MISSING;
    return LUAKIT_ERR_MISSING;
  }
  return LUAKIT_OK;
}

static const char *const k_want_names[] = {
    [LUAKIT_WANT_STRING] = "a string",   [LUAKIT_WANT_INTEGER] = "an integer",
    [LUAKIT_WANT_NUMBER] = "a number",   [LUAKIT_WANT_BOOLEAN] = "a boolean",
    [LUAKIT_WANT_TABLE] = "a table",
};

static luakit_status_t mismatch(luakit_t *kit, const char *what, const char *path,
                                luakit_want_t want) {
  lua_State *L = kit->L;
  const char *got = luaL_typename(L, -1);
  if (lua_type(L, -1) == LUA_TNUMBER && want == LUAKIT_WANT_INTEGER) {
    got = "number that is not an integer";
  }
  char msg[256];
  snprintf(msg, sizeof(msg), "%s '%.128s' is a %s, expected %s", what, path, got,
           k_want_names[want]);
  lua_pop(L, 1);
  return luakit_internal_fail(kit, LUAKIT_ERR_TYPE, msg);
}

static luakit_status_t push_root(luakit_t *kit, const void *key) {
  luakit_clear_error(kit);
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 1)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, key) != LUA_TTABLE) {
    lua_pop(L, 1);
    kit->status = LUAKIT_ERR_MISSING;
    return LUAKIT_ERR_MISSING;
  }
  return LUAKIT_OK;
}

luakit_status_t luakit_internal_lookup(luakit_t *kit, const void *key, const char *what,
                                       const char *path, luakit_want_t want, void *out) {
  if (want == LUAKIT_WANT_TABLE && !path) {
    return kit ? push_root(kit, key) : LUAKIT_ERR_ARGUMENT;
  }
  luakit_status_t status = find(kit, key, what, path, out);
  if (status != LUAKIT_OK) {
    return status;
  }
  lua_State *L = kit->L;
  int ok = 0;
  switch (want) {
  case LUAKIT_WANT_STRING:
    if (lua_type(L, -1) == LUA_TSTRING) {
      *(const char **)out = lua_tostring(L, -1);
      ok = 1;
    }
    break;
  case LUAKIT_WANT_INTEGER:
    if (lua_type(L, -1) == LUA_TNUMBER) {
      lua_Integer v = lua_tointegerx(L, -1, &ok);
      if (ok) {
        *(long long *)out = (long long)v;
      }
    }
    break;
  case LUAKIT_WANT_NUMBER:
    if (lua_type(L, -1) == LUA_TNUMBER) {
      *(double *)out = (double)lua_tonumber(L, -1);
      ok = 1;
    }
    break;
  case LUAKIT_WANT_BOOLEAN:
    if (lua_type(L, -1) == LUA_TBOOLEAN) {
      *(int *)out = lua_toboolean(L, -1);
      ok = 1;
    }
    break;
  case LUAKIT_WANT_TABLE:
    if (lua_type(L, -1) == LUA_TTABLE) {
      return LUAKIT_OK;
    }
    break;
  }
  if (!ok) {
    return mismatch(kit, what, path, want);
  }
  lua_pop(L, 1);
  return LUAKIT_OK;
}

static void copy_table(lua_State *L, int src, int seen, int depth);

static void copy_value(lua_State *L, int i, int seen, int depth) {
  if (lua_type(L, i) == LUA_TTABLE) {
    copy_table(L, i, seen, depth + 1);
  } else {
    lua_pushvalue(L, i);
  }
}

static void copy_table(lua_State *L, int src, int seen, int depth) {
  lua_pushvalue(L, src);
  if (lua_rawget(L, seen) == LUA_TTABLE) {
    return;
  }
  lua_pop(L, 1);
  if (depth > 100) {
    luaL_error(L, "table nested too deeply to copy");
  }
  luaL_checkstack(L, 6, NULL);
  lua_newtable(L);
  int dst = lua_gettop(L);
  lua_pushvalue(L, src);
  lua_pushvalue(L, dst);
  lua_rawset(L, seen);
  lua_pushnil(L);
  while (lua_next(L, src)) {
    int k = lua_absindex(L, -2);
    copy_value(L, k, seen, depth);
    copy_value(L, k + 1, seen, depth);
    lua_rawset(L, dst);
    lua_pop(L, 1);
  }
}

static const char *convert(lua_State *L) {
  int want = lua_type(L, 2);
  int got = lua_type(L, -1);
  if (want == LUA_TNUMBER && got == LUA_TNUMBER) {
    if (!lua_isinteger(L, 2)) {
      lua_pushnumber(L, lua_tonumber(L, -1));
      return NULL;
    }
    int ok = 0;
    lua_Integer v = lua_tointegerx(L, -1, &ok);
    if (!ok) {
      return "an integer";
    }
    lua_pushinteger(L, v);
    return NULL;
  }
  if (want != got) {
    switch (want) {
    case LUA_TNUMBER:
      return lua_isinteger(L, 2) ? "an integer" : "a number";
    case LUA_TSTRING:
      return "a string";
    case LUA_TBOOLEAN:
      return "a boolean";
    case LUA_TTABLE:
      return "a table";
    default:
      return lua_typename(L, want);
    }
  }
  lua_pushvalue(L, -1);
  return NULL;
}

int luakit_internal_lua_get(lua_State *L, const void *key, const char *what) {
  luaL_checktype(L, 1, LUA_TSTRING);
  find_t f = {lua_tostring(L, 1), NULL, 0};
  if (!is_path(f.path)) {
    return luaL_argerror(L, 1, lua_pushfstring(L, "malformed %s path", what));
  }
  lua_settop(L, 2);
  int has_default = !lua_isnil(L, 2);
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, key) != LUA_TTABLE) {
    lua_pop(L, 1);
    lua_pushnil(L);
  }
  walk(L, &f);
  char msg[256];
  if (f.type) {
    blocked_message(msg, sizeof(msg), what, &f);
    lua_pushvalue(L, 2);
    lua_pushstring(L, msg);
    return 2;
  }
  if (lua_isnil(L, 3)) {
    lua_pushvalue(L, 2);
    return 1;
  }
  if (has_default) {
    const char *want = convert(L);
    if (want) {
      const char *got = luaL_typename(L, 3);
      if (lua_type(L, 3) == LUA_TNUMBER && strcmp(want, "an integer") == 0) {
        got = "number that is not an integer";
      }
      snprintf(msg, sizeof(msg), "%s '%.128s' is a %s, expected %s", what, f.path, got, want);
      lua_pushvalue(L, 2);
      lua_pushstring(L, msg);
      return 2;
    }
  } else {
    lua_pushvalue(L, 3);
  }
  if (lua_type(L, -1) == LUA_TTABLE) {
    lua_newtable(L);
    copy_table(L, lua_gettop(L) - 1, lua_gettop(L), 0);
  }
  return 1;
}
