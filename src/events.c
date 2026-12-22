/* SPDX-License-Identifier: BSD-2-Clause */
#include "internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <lauxlib.h>

#include "luakit/events.h"

static const char k_key = 0;

enum { LIST = 1, FN, NAME, OWNER, DECLARED, NEXT, CURRENT, STRICT };

#define HANDLE "luakit.event"

int luakit_internal_is_name(const char *s, size_t n) {
  if (n == 0 || s[0] == '.' || s[n - 1] == '.') {
    return 0;
  }
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    if (c == '.') {
      if (s[i + 1] == '.') {
        return 0;
      }
    } else if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                 c == '_' || c == '-')) {
      return 0;
    }
  }
  return 1;
}

static void push_events(lua_State *L) {
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, &k_key) == LUA_TTABLE) {
    return;
  }
  lua_pop(L, 1);
  lua_createtable(L, STRICT, 0);
  for (int i = LIST; i <= DECLARED; i++) {
    lua_newtable(L);
    lua_rawseti(L, -2, i);
  }
  lua_pushinteger(L, 0);
  lua_rawseti(L, -2, NEXT);
  lua_pushboolean(L, 0);
  lua_rawseti(L, -2, STRICT);
  lua_pushvalue(L, -1);
  lua_rawsetp(L, LUA_REGISTRYINDEX, &k_key);
}

static int remove_id(lua_State *L, int ev, lua_Integer id) {
  lua_rawgeti(L, ev, NAME);
  if (lua_rawgeti(L, -1, id) != LUA_TSTRING) {
    lua_pop(L, 2);
    return 0;
  }
  lua_pushnil(L);
  lua_rawseti(L, -3, id);
  for (int i = FN; i <= OWNER; i += OWNER - FN) {
    lua_rawgeti(L, ev, i);
    lua_pushnil(L);
    lua_rawseti(L, -2, id);
    lua_pop(L, 1);
  }
  lua_rawgeti(L, ev, LIST);
  lua_pushvalue(L, -2);
  if (lua_rawget(L, -2) == LUA_TTABLE) {
    lua_Integer n = (lua_Integer)lua_rawlen(L, -1);
    lua_Integer at = 0;
    for (lua_Integer i = 1; i <= n; i++) {
      lua_rawgeti(L, -1, i);
      lua_Integer v = lua_tointeger(L, -1);
      lua_pop(L, 1);
      if (at) {
        lua_pushinteger(L, v);
        lua_rawseti(L, -2, i - 1);
      } else if (v == id) {
        at = i;
      }
    }
    if (at) {
      lua_pushnil(L);
      lua_rawseti(L, -2, n);
    }
    if (n <= 1) {
      lua_pushvalue(L, -3);
      lua_pushnil(L);
      lua_rawset(L, -4);
    }
  }
  lua_pop(L, 4);
  return 1;
}

static lua_Integer clear(lua_State *L, int ev, int name) {
  lua_Integer count = 0;
  if (!name) {
    lua_rawgeti(L, ev, NAME);
    lua_pushnil(L);
    while (lua_next(L, -2)) {
      count++;
      lua_pop(L, 1);
    }
    lua_pop(L, 1);
    for (int i = LIST; i <= OWNER; i++) {
      lua_newtable(L);
      lua_rawseti(L, ev, i);
    }
    return count;
  }
  lua_rawgeti(L, ev, LIST);
  lua_pushvalue(L, name);
  if (lua_rawget(L, -2) != LUA_TTABLE) {
    lua_pop(L, 2);
    return 0;
  }
  while (lua_rawlen(L, -1) > 0) {
    lua_rawgeti(L, -1, 1);
    lua_Integer id = lua_tointeger(L, -1);
    lua_pop(L, 1);
    if (!remove_id(L, ev, id)) {
      break;
    }
    count++;
  }
  lua_pop(L, 2);
  return count;
}

static int l_handle_tostring(lua_State *L) {
  lua_Integer id = *(lua_Integer *)luaL_checkudata(L, 1, HANDLE);
  const char *name = NULL;
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, &k_key) == LUA_TTABLE) {
    lua_rawgeti(L, -1, NAME);
    lua_rawgeti(L, -1, id);
    name = lua_tostring(L, -1);
  }
  lua_pushfstring(L, "event callback %I (%s)", (LUAI_UACINT)id, name ? name : "removed");
  return 1;
}

static void push_handle(lua_State *L, lua_Integer id) {
  lua_Integer *h = lua_newuserdatauv(L, sizeof(*h), 0);
  *h = id;
  if (luaL_newmetatable(L, HANDLE)) {
    lua_pushcfunction(L, l_handle_tostring);
    lua_setfield(L, -2, "__tostring");
  }
  lua_setmetatable(L, -2);
}

static void check_event(lua_State *L, int arg) {
  size_t n;
  const char *name = lua_tolstring(L, arg, &n);
  luaL_argcheck(L, luakit_internal_is_name(name, n), arg, "invalid event name");
}

int luakit_lua_event_on(lua_State *L) {
  luaL_checktype(L, 1, LUA_TSTRING);
  check_event(L, 1);
  luaL_checktype(L, 2, LUA_TFUNCTION);
  lua_settop(L, 2);
  if (luakit_internal_plugin_owner(L) < 0) {
    return luaL_error(L, "plugin '%s' is not loaded: it cannot subscribe to events",
                      lua_tostring(L, 3));
  }
  push_events(L);
  lua_rawgeti(L, 4, STRICT);
  int strict = lua_toboolean(L, -1);
  lua_pop(L, 1);
  if (strict) {
    lua_rawgeti(L, 4, DECLARED);
    lua_pushvalue(L, 1);
    int declared = lua_rawget(L, -2) != LUA_TNIL;
    lua_pop(L, 2);
    if (!declared) {
      return luaL_argerror(L, 1, lua_pushfstring(L, "unknown event '%s'", lua_tostring(L, 1)));
    }
  }
  lua_rawgeti(L, 4, NEXT);
  lua_Integer id = lua_tointeger(L, -1) + 1;
  lua_pop(L, 1);
  lua_pushinteger(L, id);
  lua_rawseti(L, 4, NEXT);

  static const int k_fields[] = {FN, NAME, OWNER};
  static const int k_values[] = {2, 1, 3};
  for (int i = 0; i < 3; i++) {
    lua_rawgeti(L, 4, k_fields[i]);
    lua_pushvalue(L, k_values[i]);
    lua_rawseti(L, -2, id);
    lua_pop(L, 1);
  }

  lua_rawgeti(L, 4, LIST);
  lua_pushvalue(L, 1);
  if (lua_rawget(L, -2) != LUA_TTABLE) {
    lua_pop(L, 1);
    lua_newtable(L);
    lua_pushvalue(L, 1);
    lua_pushvalue(L, -2);
    lua_rawset(L, -4);
  }
  lua_pushinteger(L, id);
  lua_rawseti(L, -2, (lua_Integer)lua_rawlen(L, -2) + 1);
  lua_pop(L, 2);

  push_handle(L, id);
  return 1;
}

int luakit_lua_event_off(lua_State *L) {
  if (lua_type(L, 1) == LUA_TSTRING) {
    check_event(L, 1);
    lua_settop(L, 1);
    push_events(L);
    lua_pushinteger(L, clear(L, 2, 1));
    return 1;
  }
  lua_Integer *h = luaL_testudata(L, 1, HANDLE);
  luaL_argexpected(L, h != NULL, 1, "event handle or event name");
  lua_settop(L, 1);
  push_events(L);
  lua_pushboolean(L, remove_id(L, 2, *h));
  return 1;
}

void luakit_internal_event_current(lua_State *L) {
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, &k_key) != LUA_TTABLE) {
    lua_pop(L, 1);
    lua_pushnil(L);
    return;
  }
  lua_rawgeti(L, -1, CURRENT);
  lua_remove(L, -2);
}

void luakit_internal_event_swap_owner(lua_State *L) {
  push_events(L);
  lua_rawgeti(L, -1, CURRENT);
  lua_pushvalue(L, -3);
  lua_rawseti(L, -3, CURRENT);
  lua_replace(L, -3);
  lua_pop(L, 1);
}

lua_Integer luakit_internal_event_drop_owner(lua_State *L, int owner) {
  owner = lua_absindex(L, owner);
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, &k_key) != LUA_TTABLE) {
    lua_pop(L, 1);
    return 0;
  }
  int ev = lua_gettop(L);
  lua_Integer removed = 0;
  lua_rawgeti(L, ev, OWNER);
  lua_pushnil(L);
  while (lua_next(L, -2)) {
    int mine = lua_rawequal(L, -1, owner);
    lua_pop(L, 1);
    if (mine) {
      removed += remove_id(L, ev, lua_tointeger(L, -1));
    }
  }
  lua_pop(L, 2);
  return removed;
}

void luakit_internal_push_value(lua_State *L, const luakit_value_t *a) {
  switch (a->type) {
  case LUAKIT_VALUE_STRING:
    lua_pushstring(L, a->value.string);
    break;
  case LUAKIT_VALUE_INTEGER:
    lua_pushinteger(L, (lua_Integer)a->value.integer);
    break;
  case LUAKIT_VALUE_NUMBER:
    lua_pushnumber(L, (lua_Number)a->value.number);
    break;
  case LUAKIT_VALUE_BOOLEAN:
    lua_pushboolean(L, a->value.boolean != 0);
    break;
  case LUAKIT_VALUE_PUSH: {
    int top = lua_gettop(L);
    a->value.push.fn(L, a->value.push.data);
    if (lua_gettop(L) == top) {
      lua_pushnil(L);
    }
    lua_settop(L, top + 1);
    break;
  }
  default:
    lua_pushnil(L);
    break;
  }
}

int luakit_internal_check_values(const luakit_value_t *values, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if ((unsigned)values[i].type > LUAKIT_VALUE_PUSH ||
        (values[i].type == LUAKIT_VALUE_STRING && !values[i].value.string) ||
        (values[i].type == LUAKIT_VALUE_PUSH && !values[i].value.push.fn)) {
      return (int)i + 1;
    }
  }
  return 0;
}

int luakit_internal_deliver(lua_State *L, luakit_t *kit, int n, luakit_result_fn fn,
                            void *data) {
  luakit_value_t values[LUAKIT_EVENT_MAX_ARGS];
  int count = n < LUAKIT_EVENT_MAX_ARGS ? n : LUAKIT_EVENT_MAX_ARGS;
  for (int i = 0; i < count; i++) {
    int at = lua_gettop(L) - n + 1 + i;
    luakit_value_t *v = &values[i];
    switch (lua_type(L, at)) {
    case LUA_TNIL:
      *v = luakit_value_nil();
      break;
    case LUA_TBOOLEAN:
      *v = luakit_value_boolean(lua_toboolean(L, at));
      break;
    case LUA_TNUMBER:
      *v = lua_isinteger(L, at) ? luakit_value_integer((long long)lua_tointeger(L, at))
                                : luakit_value_number((double)lua_tonumber(L, at));
      break;
    case LUA_TSTRING:
      *v = luakit_value_string(lua_tostring(L, at));
      break;
    default:
      v->type = LUAKIT_VALUE_OTHER;
      v->value.string = luaL_typename(L, at);
      break;
    }
  }
  return fn(kit, values, (size_t)count, data);
}

int luakit_internal_invoke(lua_State *L, luakit_invoke_t *iv, const char *label) {
  luaL_checkstack(L, iv->nargs + 8, "too many arguments");
  lua_Debug ar;
  lua_pushvalue(L, -1);
  lua_getinfo(L, ">S", &ar);
  for (int a = 0; a < iv->nargs; a++) {
    luakit_internal_push_value(L, &iv->args[a]);
  }
  lua_pushvalue(L, -(iv->nargs + 2));
  luakit_internal_event_swap_owner(L);
  lua_replace(L, -(iv->nargs + 3));
  int base = lua_gettop(L) - iv->nargs - 1;
  int rc = luakit_internal_pcall(iv->kit, iv->nargs, iv->on_result ? LUA_MULTRET : 0);
  int stop = 0;
  if (rc == LUA_OK && iv->on_result) {
    stop = luakit_internal_deliver(L, iv->kit, lua_gettop(L) - base, iv->on_result,
                                   iv->data) == LUAKIT_EVENT_STOP;
    lua_settop(L, base);
  }
  if (rc != LUA_OK) {
    char prefix[LUA_IDSIZE + 200];
    if (ar.linedefined > 0) {
      snprintf(prefix, sizeof(prefix), "%.128s (%s:%d): ", label, ar.short_src,
               ar.linedefined);
    } else {
      snprintf(prefix, sizeof(prefix), "%.128s (%s): ", label, ar.short_src);
    }
    iv->status = luakit_internal_fail_top_prefixed(iv->kit, luakit_internal_status(rc), prefix);
  }
  luakit_internal_event_swap_owner(L);
  lua_pop(L, 1);
  return stop;
}

typedef struct {
  luakit_invoke_t iv;
  const char *event;
} emit_t;

static int l_dispatch(lua_State *L) {
  emit_t *e = lua_touserdata(L, 1);
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, &k_key) != LUA_TTABLE) {
    return 0;
  }
  lua_rawgeti(L, 2, LIST);
  lua_pushstring(L, e->event);
  if (lua_rawget(L, -2) != LUA_TTABLE) {
    return 0;
  }
  lua_Integer n = (lua_Integer)lua_rawlen(L, 4);
  lua_createtable(L, (int)n, 0);
  for (lua_Integer i = 1; i <= n; i++) {
    lua_rawgeti(L, 4, i);
    lua_rawseti(L, 5, i);
  }
  for (lua_Integer i = 1; i <= n; i++) {
    lua_rawgeti(L, 5, i);
    lua_Integer id = lua_tointeger(L, -1);
    lua_pop(L, 1);
    lua_rawgeti(L, 2, FN);
    int t = lua_rawgeti(L, -1, id);
    lua_remove(L, -2);
    if (t != LUA_TFUNCTION) {
      lua_pop(L, 1);
      continue;
    }
    lua_rawgeti(L, 2, OWNER);
    lua_rawgeti(L, -1, id);
    lua_remove(L, -2);
    lua_insert(L, -2);
    char label[128];
    snprintf(label, sizeof(label), "event '%.64s', callback %lld", e->event, (long long)id);
    if (luakit_internal_invoke(L, &e->iv, label)) {
      break;
    }
  }
  return 0;
}

static luakit_status_t check_args(luakit_t *kit, const char *event, const luakit_value_t *args,
                                  size_t nargs) {
  char msg[160];
  if (!event || !luakit_internal_is_name(event, strlen(event))) {
    snprintf(msg, sizeof(msg), "luakit_event_emit: invalid event name '%.64s'",
             event ? event : "(null)");
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, msg);
  }
  if (nargs > LUAKIT_EVENT_MAX_ARGS || (nargs && !args)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT,
                                nargs > LUAKIT_EVENT_MAX_ARGS
                                    ? "luakit_event_emit: too many arguments"
                                    : "luakit_event_emit: args is NULL");
  }
  int bad = luakit_internal_check_values(args, nargs);
  if (bad) {
    snprintf(msg, sizeof(msg), "luakit_event_emit: argument %d of '%.64s' is invalid", bad,
             event);
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, msg);
  }
  return LUAKIT_OK;
}

luakit_status_t luakit_event_emit(luakit_t *kit, const char *event, const luakit_value_t *args,
                                  size_t nargs) {
  return luakit_event_emit_results(kit, event, args, nargs, NULL, NULL);
}

luakit_status_t luakit_event_emit_results(luakit_t *kit, const char *event,
                                          const luakit_value_t *args, size_t nargs,
                                          luakit_result_fn on_result, void *data) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  if (kit->emit_depth == 0) {
    luakit_clear_error(kit);
  }
  luakit_status_t status = check_args(kit, event, args, nargs);
  if (status != LUAKIT_OK) {
    return status;
  }
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 2)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  emit_t e = {{kit, args, (int)nargs, on_result, data, LUAKIT_OK}, event};
  kit->emit_depth++;
  lua_pushcfunction(L, l_dispatch);
  lua_pushlightuserdata(L, &e);
  int rc = lua_pcall(L, 1, 0, 0);
  kit->emit_depth--;
  if (rc != LUA_OK) {
    return luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  return e.iv.status;
}

static int l_clear(lua_State *L) {
  const char *event = lua_touserdata(L, 1);
  lua_settop(L, 0);
  if (event) {
    lua_pushstring(L, event);
  } else {
    lua_pushnil(L);
  }
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, &k_key) == LUA_TTABLE) {
    clear(L, 2, event ? 1 : 0);
  }
  return 0;
}

luakit_status_t luakit_event_clear(luakit_t *kit, const char *event) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  if (event && !luakit_internal_is_name(event, strlen(event))) {
    char msg[128];
    snprintf(msg, sizeof(msg), "luakit_event_clear: invalid event name '%.64s'", event);
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, msg);
  }
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 2)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  lua_pushcfunction(L, l_clear);
  lua_pushlightuserdata(L, (void *)event);
  int rc = lua_pcall(L, 1, 0, 0);
  if (rc != LUA_OK) {
    return luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  return LUAKIT_OK;
}

static int l_declare(lua_State *L) {
  const char *event = lua_touserdata(L, 1);
  int strict = (int)lua_tointeger(L, 2);
  push_events(L);
  if (event) {
    lua_rawgeti(L, -1, DECLARED);
    lua_pushstring(L, event);
    lua_pushboolean(L, 1);
    lua_rawset(L, -3);
    lua_pop(L, 1);
  }
  if (strict >= 0) {
    lua_pushboolean(L, strict);
    lua_rawseti(L, -2, STRICT);
  }
  return 0;
}

static luakit_status_t declare(luakit_t *kit, const char *event, int strict) {
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 3)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  lua_pushcfunction(L, l_declare);
  lua_pushlightuserdata(L, (void *)event);
  lua_pushinteger(L, strict);
  int rc = lua_pcall(L, 2, 0, 0);
  return rc == LUA_OK ? LUAKIT_OK : luakit_internal_fail_top(kit, luakit_internal_status(rc));
}

luakit_status_t luakit_event_declare(luakit_t *kit, const char *event) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  if (!event || !luakit_internal_is_name(event, strlen(event))) {
    char msg[128];
    snprintf(msg, sizeof(msg), "luakit_event_declare: invalid event name '%.64s'",
             event ? event : "(null)");
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, msg);
  }
  return declare(kit, event, -1);
}

luakit_status_t luakit_event_set_strict(luakit_t *kit, int strict) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  return declare(kit, strict ? "theme_changed" : NULL, strict != 0);
}

static int compare_strings(const void *a, const void *b) {
  return strcmp(*(const char *const *)a, *(const char *const *)b);
}

int luakit_lua_event_list(lua_State *L) {
  lua_settop(L, 0);
  push_events(L);
  lua_rawgeti(L, 1, DECLARED);
  lua_Integer n = 0;
  lua_pushnil(L);
  while (lua_next(L, 2)) {
    n++;
    lua_pop(L, 1);
  }
  const char **names = n ? lua_newuserdatauv(L, (size_t)n * sizeof(*names), 0) : NULL;
  lua_Integer k = 0;
  lua_pushnil(L);
  while (lua_next(L, 2)) {
    lua_pop(L, 1);
    names[k++] = lua_tostring(L, -1);
  }
  if (n > 1) {
    qsort(names, (size_t)n, sizeof(*names), compare_strings);
  }
  lua_createtable(L, (int)n, 0);
  for (lua_Integer i = 0; i < n; i++) {
    lua_pushstring(L, names[i]);
    lua_rawseti(L, -2, i + 1);
  }
  return 1;
}
