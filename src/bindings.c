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
  void *data;
  const luakit_constant_t *constants;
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
  for (const luakit_constant_t *c = r->constants; c && c->name; c++) {
    lua_pushstring(L, c->name);
    int type = lua_rawget(L, t);
    lua_pop(L, 1);
    if (type == LUA_TTABLE || type == LUA_TFUNCTION) {
      refuse(r, r->ns ? r->ns : "", r->ns ? (int)strlen(r->ns) : 0, c->name, type, L);
      return 0;
    }
  }
  for (const luaL_Reg *f = r->functions; f && f->name; f++) {
    lua_pushstring(L, f->name);
    if (r->data) {
      lua_pushlightuserdata(L, r->data);
      lua_pushcclosure(L, f->func, 1);
    } else {
      lua_pushcfunction(L, f->func);
    }
    lua_rawset(L, t);
  }
  for (const luakit_constant_t *c = r->constants; c && c->name; c++) {
    lua_pushstring(L, c->name);
    luakit_internal_push_value(L, &c->value);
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
  reg_t r = {"luakit_register_function", NULL, one, LUAKIT_OK, "", NULL, NULL};
  if (check_functions(kit, r.api, one) != LUAKIT_OK) {
    return luakit_status(kit);
  }
  return run_register(kit, &r);
}

luakit_status_t luakit_register_functions(luakit_t *kit, const luaL_Reg *functions) {
  return luakit_register_functions_data(kit, functions, NULL);
}

luakit_status_t luakit_register_functions_data(luakit_t *kit, const luaL_Reg *functions,
                                               void *data) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  reg_t r = {"luakit_register_functions", NULL, functions, LUAKIT_OK, "", data, NULL};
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
  return luakit_register_namespace_data(kit, ns, functions, NULL);
}

luakit_status_t luakit_register_namespace_data(luakit_t *kit, const char *ns,
                                               const luaL_Reg *functions, void *data) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  reg_t r = {"luakit_register_namespace", ns, functions, LUAKIT_OK, "", data, NULL};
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

void *luakit_binding_data(lua_State *L) {
  return L ? lua_touserdata(L, lua_upvalueindex(1)) : NULL;
}

luakit_status_t luakit_register_constants(luakit_t *kit, const char *ns,
                                          const luakit_constant_t *constants) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  const char *api = "luakit_register_constants";
  char msg[256];
  if (!constants) {
    snprintf(msg, sizeof(msg), "%s: constants is NULL", api);
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, msg);
  }
  if (ns && !is_namespace(ns)) {
    snprintf(msg, sizeof(msg), "%s: invalid namespace name '%.64s'", api, ns);
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, msg);
  }
  for (const luakit_constant_t *c = constants; c->name; c++) {
    if (!is_identifier(c->name, strlen(c->name))) {
      snprintf(msg, sizeof(msg), "%s: invalid constant name '%.64s'", api, c->name);
      return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, msg);
    }
    if (luakit_internal_check_values(&c->value, 1)) {
      snprintf(msg, sizeof(msg), "%s: constant '%.64s' has an invalid value", api, c->name);
      return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, msg);
    }
  }
  reg_t r = {api, ns, NULL, LUAKIT_OK, "", NULL, constants};
  return run_register(kit, &r);
}

typedef struct {
  const char *name;
  const luaL_Reg *methods;
  const luaL_Reg *metamethods;
  void *data;
} class_t;

static void set_functions(lua_State *L, int t, const luaL_Reg *fns, void *data) {
  for (const luaL_Reg *f = fns; f && f->name; f++) {
    lua_pushstring(L, f->name);
    if (data) {
      lua_pushlightuserdata(L, data);
      lua_pushcclosure(L, f->func, 1);
    } else {
      lua_pushcfunction(L, f->func);
    }
    lua_rawset(L, t);
  }
}

static int l_class(lua_State *L) {
  class_t *c = lua_touserdata(L, 1);
  luaL_newmetatable(L, c->name);
  int mt = lua_gettop(L);
  if (c->methods) {
    lua_pushliteral(L, "__index");
    if (lua_rawget(L, mt) != LUA_TTABLE) {
      lua_pop(L, 1);
      lua_newtable(L);
      lua_pushliteral(L, "__index");
      lua_pushvalue(L, -2);
      lua_rawset(L, mt);
    }
    set_functions(L, lua_gettop(L), c->methods, c->data);
  }
  set_functions(L, mt, c->metamethods, c->data);
  return 0;
}

luakit_status_t luakit_class_define(luakit_t *kit, const char *name, const luaL_Reg *methods,
                                    const luaL_Reg *metamethods, void *data) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  const char *api = "luakit_class_define";
  char msg[256];
  if (!name || !luakit_internal_is_name(name, strlen(name))) {
    snprintf(msg, sizeof(msg), "%s: invalid class name '%.64s'", api, name ? name : "(null)");
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, msg);
  }
  if (check_functions(kit, api, methods) != LUAKIT_OK) {
    return luakit_status(kit);
  }
  for (const luaL_Reg *f = metamethods; f && f->name; f++) {
    if (strncmp(f->name, "__", 2) != 0 || !is_identifier(f->name, strlen(f->name)) || !f->func ||
        (methods && strcmp(f->name, "__index") == 0)) {
      snprintf(msg, sizeof(msg), "%s: invalid metamethod '%.64s'%s", api, f->name,
               methods && strcmp(f->name, "__index") == 0 ? " (methods already set __index)"
                                                          : "");
      return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, msg);
    }
  }
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 2)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  class_t c = {name, methods, metamethods, data};
  lua_pushcfunction(L, l_class);
  lua_pushlightuserdata(L, &c);
  int rc = lua_pcall(L, 1, 0, 0);
  return rc == LUA_OK ? LUAKIT_OK : luakit_internal_fail_top(kit, luakit_internal_status(rc));
}

void *luakit_class_new(lua_State *L, const char *name, size_t size) {
  if (luaL_getmetatable(L, name) != LUA_TTABLE) {
    lua_pop(L, 1);
    luaL_error(L, "unknown class '%s'", name);
    return NULL;
  }
  void *p = lua_newuserdatauv(L, size, 1);
  memset(p, 0, size);
  lua_insert(L, -2);
  lua_setmetatable(L, -2);
  return p;
}

void *luakit_class_check(lua_State *L, int index, const char *name) {
  return luaL_checkudata(L, index, name);
}

void *luakit_class_test(lua_State *L, int index, const char *name) {
  return luaL_testudata(L, index, name);
}
