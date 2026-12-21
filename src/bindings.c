/* SPDX-License-Identifier: BSD-2-Clause */
#include "internal.h"

#include <stdio.h>
#include <string.h>

#include "luakit/bindings.h"

static const char *const k_keywords[] = {
    "and",   "break", "do",   "else", "elseif", "end",    "false", "for",
    "function", "goto", "if", "in",   "local",  "nil",    "not",   "or",
    "repeat", "return", "then", "true", "until", "while", NULL};

typedef struct {
  const char *api;
  const char *ns;
  const luaL_Reg *functions;
  luakit_status_t status;
  char message[256];
} reg_t;

static int is_alpha_(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static int is_identifier(const char *s, size_t n) {
  if (n == 0 || !is_alpha_(s[0])) {
    return 0;
  }
  for (size_t i = 1; i < n; i++) {
    if (!is_alpha_(s[i]) && !(s[i] >= '0' && s[i] <= '9')) {
      return 0;
    }
  }
  for (int i = 0; k_keywords[i]; i++) {
    if (strlen(k_keywords[i]) == n && memcmp(k_keywords[i], s, n) == 0) {
      return 0;
    }
  }
  return 1;
}

static int is_namespace(const char *ns) {
  for (const char *p = ns;;) {
    const char *dot = strchr(p, '.');
    size_t n = dot ? (size_t)(dot - p) : strlen(p);
    if (!is_identifier(p, n)) {
      return 0;
    }
    if (!dot) {
      return 1;
    }
    p = dot + 1;
  }
}

static luakit_status_t check_functions(luakit_t *kit, const char *api, const luaL_Reg *fns) {
  char msg[256];
  for (const luaL_Reg *f = fns; f && f->name; f++) {
    if (!is_identifier(f->name, strlen(f->name))) {
      snprintf(msg, sizeof(msg), "%s: invalid function name '%.64s'", api, f->name);
      return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, msg);
    }
    if (!f->func) {
      snprintf(msg, sizeof(msg), "%s: function '%.64s' is NULL", api, f->name);
      return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, msg);
    }
  }
  return LUAKIT_OK;
}

static void refuse(reg_t *r, const char *path, int path_len, const char *name, int type,
                   lua_State *L) {
  r->status = LUAKIT_ERR_EXISTS;
  snprintf(r->message, sizeof(r->message), "%s: '%.*s%s%.64s' is already a %s value", r->api,
           path_len, path, name && path_len ? "." : "", name ? name : "", lua_typename(L, type));
}

static void set_loaded(lua_State *L, const char *name, size_t n) {
  luaL_getsubtable(L, LUA_REGISTRYINDEX, LUA_LOADED_TABLE);
  lua_pushlstring(L, name, n);
  if (lua_rawget(L, -2) == LUA_TNIL) {
    lua_pushlstring(L, name, n);
    lua_pushvalue(L, -4);
    lua_rawset(L, -4);
  }
  lua_pop(L, 2);
}

static int push_namespace(lua_State *L, reg_t *r) {
  lua_pushglobaltable(L);
  for (const char *p = r->ns;;) {
    const char *dot = strchr(p, '.');
    size_t n = dot ? (size_t)(dot - p) : strlen(p);
    lua_pushlstring(L, p, n);
    int type = lua_rawget(L, -2);
    if (type == LUA_TNIL) {
      lua_pop(L, 1);
      lua_newtable(L);
      lua_pushlstring(L, p, n);
      lua_pushvalue(L, -2);
      lua_rawset(L, -4);
      if (p == r->ns) {
        set_loaded(L, p, n);
      }
    } else if (type != LUA_TTABLE) {
      refuse(r, r->ns, (int)(p + n - r->ns), NULL, type, L);
      return 0;
    }
    lua_remove(L, -2);
    if (!dot) {
      return 1;
    }
    p = dot + 1;
  }
}

static int l_register(lua_State *L) {
  reg_t *r = lua_touserdata(L, 1);
  if (r->ns) {
    if (!push_namespace(L, r)) {
      return 0;
    }
  } else {
    lua_pushglobaltable(L);
  }
  int t = lua_gettop(L);
  for (const luaL_Reg *f = r->functions; f && f->name; f++) {
    lua_pushstring(L, f->name);
    int type = lua_rawget(L, t);
    lua_pop(L, 1);
    if (type != LUA_TNIL && type != LUA_TFUNCTION) {
      refuse(r, r->ns ? r->ns : "", r->ns ? (int)strlen(r->ns) : 0, f->name, type, L);
      return 0;
    }
  }
  for (const luaL_Reg *f = r->functions; f && f->name; f++) {
    lua_pushstring(L, f->name);
    lua_pushcfunction(L, f->func);
    lua_rawset(L, t);
  }
  return 0;
}

static luakit_status_t run_register(luakit_t *kit, reg_t *r) {
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 2)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  lua_pushcfunction(L, l_register);
  lua_pushlightuserdata(L, r);
  int rc = lua_pcall(L, 1, 0, 0);
  if (rc != LUA_OK) {
    return luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  if (r->status != LUAKIT_OK) {
    return luakit_internal_fail(kit, r->status, r->message);
  }
  return LUAKIT_OK;
}

luakit_status_t luakit_register_function(luakit_t *kit, const char *name, lua_CFunction fn) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  if (!name) {
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT,
                                "luakit_register_function: name is NULL");
  }
  luaL_Reg one[] = {{name, fn}, {NULL, NULL}};
  reg_t r = {"luakit_register_function", NULL, one, LUAKIT_OK, ""};
  if (check_functions(kit, r.api, one) != LUAKIT_OK) {
    return luakit_status(kit);
  }
  return run_register(kit, &r);
}

luakit_status_t luakit_register_functions(luakit_t *kit, const luaL_Reg *functions) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  reg_t r = {"luakit_register_functions", NULL, functions, LUAKIT_OK, ""};
  if (!functions) {
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT,
                                "luakit_register_functions: functions is NULL");
  }
  if (check_functions(kit, r.api, functions) != LUAKIT_OK) {
    return luakit_status(kit);
  }
  return run_register(kit, &r);
}

luakit_status_t luakit_register_namespace(luakit_t *kit, const char *ns,
                                          const luaL_Reg *functions) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  reg_t r = {"luakit_register_namespace", ns, functions, LUAKIT_OK, ""};
  if (!ns || !is_namespace(ns)) {
    char msg[256];
    snprintf(msg, sizeof(msg), "%s: invalid namespace name '%.64s'", r.api,
             ns ? ns : "(null)");
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, msg);
  }
  if (check_functions(kit, r.api, functions) != LUAKIT_OK) {
    return luakit_status(kit);
  }
  return run_register(kit, &r);
}
