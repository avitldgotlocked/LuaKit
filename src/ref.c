/* SPDX-License-Identifier: BSD-2-Clause */
#include "internal.h"

#include <stdio.h>
#include <string.h>

#include <lauxlib.h>

#include "luakit/ref.h"

static const char k_key = 0;

enum { FNS = 1, OWNERS, NEXT };

static void push_refs(lua_State *L) {
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, &k_key) == LUA_TTABLE) {
    return;
  }
  lua_pop(L, 1);
  lua_createtable(L, NEXT, 0);
  for (int i = FNS; i <= OWNERS; i++) {
    lua_newtable(L);
    lua_rawseti(L, -2, i);
  }
  lua_pushinteger(L, 0);
  lua_rawseti(L, -2, NEXT);
  lua_pushvalue(L, -1);
  lua_rawsetp(L, LUA_REGISTRYINDEX, &k_key);
}

static int l_new(lua_State *L) {
  lua_Integer *out = lua_touserdata(L, 1);
  push_refs(L);
  lua_rawgeti(L, 4, NEXT);
  lua_Integer id = lua_tointeger(L, -1) + 1;
  lua_pop(L, 1);
  lua_pushinteger(L, id);
  lua_rawseti(L, 4, NEXT);
  lua_rawgeti(L, 4, FNS);
  lua_pushvalue(L, 2);
  lua_rawseti(L, -2, id);
  lua_rawgeti(L, 4, OWNERS);
  lua_pushvalue(L, 3);
  lua_rawseti(L, -2, id);
  *out = id;
  return 0;
}

luakit_ref_t luakit_ref_new(lua_State *L, int index) {
  if (!L || !lua_checkstack(L, 8)) {
    return 0;
  }
  index = lua_absindex(L, index);
  if (lua_type(L, index) != LUA_TFUNCTION) {
    return 0;
  }
  int top = lua_gettop(L);
  if (luakit_internal_plugin_owner(L) < 0) {
    lua_settop(L, top);
    return 0;
  }
  lua_Integer id = 0;
  lua_pushcfunction(L, l_new);
  lua_pushlightuserdata(L, &id);
  lua_pushvalue(L, index);
  lua_pushvalue(L, top + 1);
  int rc = lua_pcall(L, 3, 0, 0);
  lua_settop(L, top);
  return rc == LUA_OK ? (luakit_ref_t)id : 0;
}

static int push_slot(lua_State *L, int field, luakit_ref_t ref) {
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, &k_key) != LUA_TTABLE) {
    lua_pop(L, 1);
    lua_pushnil(L);
    return LUA_TNIL;
  }
  lua_rawgeti(L, -1, field);
  int t = lua_rawgeti(L, -1, (lua_Integer)ref);
  lua_replace(L, -3);
  lua_pop(L, 1);
  return t;
}

static lua_Integer last_id(lua_State *L) {
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, &k_key) != LUA_TTABLE) {
    lua_pop(L, 1);
    return 0;
  }
  lua_rawgeti(L, -1, NEXT);
  lua_Integer n = lua_tointeger(L, -1);
  lua_pop(L, 2);
  return n;
}

typedef struct {
  luakit_invoke_t iv;
  luakit_ref_t ref;
  int found;
} call_t;

static int l_call(lua_State *L) {
  call_t *c = lua_touserdata(L, 1);
  if (push_slot(L, FNS, c->ref) != LUA_TFUNCTION) {
    return 0;
  }
  c->found = 1;
  push_slot(L, OWNERS, c->ref);
  lua_insert(L, -2);
  char label[64];
  snprintf(label, sizeof(label), "function reference %lld", (long long)c->ref);
  luakit_internal_invoke(L, &c->iv, label);
  return 0;
}

static luakit_status_t missing(luakit_t *kit, luakit_ref_t ref, const char *api) {
  if (ref > 0 && ref <= last_id(kit->L)) {
    kit->status = LUAKIT_ERR_STALE;
    return LUAKIT_ERR_STALE;
  }
  char msg[96];
  snprintf(msg, sizeof(msg), "%s: no function reference %lld", api, (long long)ref);
  return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, msg);
}

luakit_status_t luakit_ref_call(luakit_t *kit, luakit_ref_t ref, const luakit_value_t *args,
                                size_t nargs, luakit_result_fn on_result, void *data) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  if (kit->emit_depth == 0) {
    luakit_clear_error(kit);
  }
  if (nargs > LUAKIT_EVENT_MAX_ARGS || (nargs && !args) ||
      luakit_internal_check_values(args, nargs)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, "luakit_ref_call: invalid arguments");
  }
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 4)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  call_t c = {{kit, args, (int)nargs, on_result, data, LUAKIT_OK}, ref, 0};
  kit->emit_depth++;
  lua_pushcfunction(L, l_call);
  lua_pushlightuserdata(L, &c);
  int rc = lua_pcall(L, 1, 0, 0);
  kit->emit_depth--;
  if (rc != LUA_OK) {
    return luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  if (!c.found) {
    return missing(kit, ref, "luakit_ref_call");
  }
  return c.iv.status;
}

int luakit_ref_valid(luakit_t *kit, luakit_ref_t ref) {
  if (!kit || ref <= 0 || !lua_checkstack(kit->L, 4)) {
    return 0;
  }
  int valid = push_slot(kit->L, FNS, ref) == LUA_TFUNCTION;
  lua_pop(kit->L, 1);
  return valid;
}

const char *luakit_ref_owner(luakit_t *kit, luakit_ref_t ref) {
  if (!luakit_ref_valid(kit, ref)) {
    return NULL;
  }
  push_slot(kit->L, OWNERS, ref);
  const char *owner = lua_type(kit->L, -1) == LUA_TSTRING ? lua_tostring(kit->L, -1) : NULL;
  lua_pop(kit->L, 1);
  return owner;
}

luakit_status_t luakit_ref_push(luakit_t *kit, luakit_ref_t ref) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  if (!lua_checkstack(kit->L, 4)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  if (push_slot(kit->L, FNS, ref) != LUA_TFUNCTION) {
    lua_pop(kit->L, 1);
    return missing(kit, ref, "luakit_ref_push");
  }
  return LUAKIT_OK;
}

void luakit_ref_free(luakit_t *kit, luakit_ref_t ref) {
  if (!kit || ref <= 0 || !lua_checkstack(kit->L, 4)) {
    return;
  }
  lua_State *L = kit->L;
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, &k_key) == LUA_TTABLE) {
    for (int i = FNS; i <= OWNERS; i++) {
      lua_rawgeti(L, -1, i);
      lua_pushnil(L);
      lua_rawseti(L, -2, (lua_Integer)ref);
      lua_pop(L, 1);
    }
  }
  lua_pop(L, 1);
}

void luakit_internal_ref_drop_owner(lua_State *L, int owner) {
  owner = lua_absindex(L, owner);
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, &k_key) != LUA_TTABLE) {
    lua_pop(L, 1);
    return;
  }
  int r = lua_gettop(L);
  lua_rawgeti(L, r, FNS);
  lua_rawgeti(L, r, OWNERS);
  lua_pushnil(L);
  while (lua_next(L, r + 2)) {
    int mine = lua_rawequal(L, -1, owner);
    lua_pop(L, 1);
    if (mine) {
      lua_pushvalue(L, -1);
      lua_pushnil(L);
      lua_rawset(L, r + 1);
      lua_pushvalue(L, -1);
      lua_pushnil(L);
      lua_rawset(L, r + 2);
    }
  }
  lua_settop(L, r - 1);
}
