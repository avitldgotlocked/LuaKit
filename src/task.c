/* SPDX-License-Identifier: BSD-2-Clause */
#include "internal.h"

#include <stdio.h>
#include <string.h>

#include <lauxlib.h>

#include "luakit/task.h"

static const char k_key = 0;

enum { THREADS = 1, IDS, OWNERS, PENDING, NEXT };

static void push_tasks(lua_State *L) {
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, &k_key) == LUA_TTABLE) {
    return;
  }
  lua_pop(L, 1);
  lua_createtable(L, NEXT, 0);
  for (int i = THREADS; i <= PENDING; i++) {
    lua_newtable(L);
    lua_rawseti(L, -2, i);
  }
  lua_pushinteger(L, 0);
  lua_rawseti(L, -2, NEXT);
  lua_pushvalue(L, -1);
  lua_rawsetp(L, LUA_REGISTRYINDEX, &k_key);
}

static void forget(lua_State *L, int tasks, lua_Integer id) {
  lua_rawgeti(L, tasks, THREADS);
  if (lua_rawgeti(L, -1, id) == LUA_TTHREAD) {
    lua_rawgeti(L, tasks, IDS);
    lua_insert(L, -2);
    lua_pushnil(L);
    lua_rawset(L, -3);
    lua_pop(L, 1);
  } else {
    lua_pop(L, 1);
  }
  lua_pop(L, 1);
  for (int i = THREADS; i <= PENDING; i++) {
    if (i == IDS) {
      continue;
    }
    lua_rawgeti(L, tasks, i);
    lua_pushnil(L);
    lua_rawseti(L, -2, id);
    lua_pop(L, 1);
  }
}

static int task_alive(lua_State *L, int tasks, lua_Integer id) {
  lua_rawgeti(L, tasks, THREADS);
  int alive = lua_rawgeti(L, -1, id) == LUA_TTHREAD;
  lua_pop(L, 2);
  return alive;
}

static luakit_status_t report(luakit_t *kit, lua_State *L, lua_State *co, lua_Integer id,
                              int rc) {
  lua_xmove(co, L, 1);
  int err = lua_gettop(L);
  if (kit->opts.traceback) {
    const char *msg = lua_type(L, err) == LUA_TSTRING ? lua_tostring(L, err)
                                                      : luaL_tolstring(L, err, NULL);
    luaL_traceback(L, co, msg, 0);
    lua_replace(L, err);
    lua_settop(L, err);
  }
  char prefix[48];
  snprintf(prefix, sizeof(prefix), "task %lld: ", (long long)id);
  return luakit_internal_fail_top_prefixed(kit, luakit_internal_status(rc), prefix);
}

static luakit_status_t drive(luakit_t *kit, lua_State *L, int tasks, lua_Integer id,
                             lua_State *co, int nargs) {
  for (;;) {
    lua_rawgeti(L, tasks, OWNERS);
    lua_rawgeti(L, -1, id);
    lua_remove(L, -2);
    luakit_internal_event_swap_owner(L);
    int nres = 0;
    kit->depth++;
    int rc = lua_resume(co, L, nargs, &nres);
    kit->depth--;
    luakit_internal_event_swap_owner(L);
    lua_pop(L, 1);
    if (rc == LUA_YIELD) {
      lua_pop(co, nres);
      if (!task_alive(L, tasks, id)) {
        return LUAKIT_OK;
      }
      lua_rawgeti(L, tasks, PENDING);
      if (lua_rawgeti(L, -1, id) != LUA_TTABLE) {
        lua_pop(L, 2);
        return LUAKIT_OK;
      }
      lua_pushnil(L);
      lua_rawseti(L, -3, id);
      int queued = lua_gettop(L);
      lua_getfield(L, queued, "n");
      nargs = (int)lua_tointeger(L, -1);
      lua_pop(L, 1);
      luaL_checkstack(co, nargs + 4, "too many task results");
      for (int i = 1; i <= nargs; i++) {
        lua_rawgeti(L, queued, i);
      }
      lua_xmove(L, co, nargs);
      lua_pop(L, 2);
      continue;
    }
    luakit_status_t status = rc == LUA_OK ? LUAKIT_OK : report(kit, L, co, id, rc);
    forget(L, tasks, id);
    return status;
  }
}

int luakit_lua_async(lua_State *L) {
  luaL_checktype(L, 1, LUA_TFUNCTION);
  luakit_t *kit = luakit_from_state(L);
  int nargs = lua_gettop(L) - 1;
  if (luakit_internal_plugin_owner(L) < 0) {
    return luaL_error(L, "plugin '%s' is not loaded: it cannot start a task",
                      lua_tostring(L, -1));
  }
  int owner = lua_gettop(L);
  push_tasks(L);
  int tasks = lua_gettop(L);
  lua_rawgeti(L, tasks, NEXT);
  lua_Integer id = lua_tointeger(L, -1) + 1;
  lua_pop(L, 1);
  lua_pushinteger(L, id);
  lua_rawseti(L, tasks, NEXT);
  lua_State *co = lua_newthread(L);
  int thread = lua_gettop(L);
  lua_rawgeti(L, tasks, THREADS);
  lua_pushvalue(L, thread);
  lua_rawseti(L, -2, id);
  lua_rawgeti(L, tasks, IDS);
  lua_pushvalue(L, thread);
  lua_pushinteger(L, id);
  lua_rawset(L, -3);
  lua_rawgeti(L, tasks, OWNERS);
  lua_pushvalue(L, owner);
  lua_rawseti(L, -2, id);
  lua_pop(L, 3);
  luaL_checkstack(co, nargs + 4, "too many task arguments");
  for (int i = 1; i <= nargs + 1; i++) {
    lua_pushvalue(L, i);
  }
  lua_xmove(L, co, nargs + 1);
  drive(kit, L, tasks, id, co, nargs);
  return 0;
}

luakit_task_t luakit_task_current(lua_State *L) {
  if (!L || !lua_checkstack(L, 4)) {
    return 0;
  }
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, &k_key) != LUA_TTABLE) {
    lua_pop(L, 1);
    return 0;
  }
  lua_rawgeti(L, -1, IDS);
  lua_pushthread(L);
  lua_rawget(L, -2);
  luakit_task_t id = (luakit_task_t)lua_tointeger(L, -1);
  lua_pop(L, 3);
  return id;
}

typedef struct {
  luakit_t *kit;
  luakit_task_t task;
  const luakit_value_t *values;
  int n;
  int found;
  luakit_status_t status;
} resume_t;

static int l_resume(lua_State *L) {
  resume_t *r = lua_touserdata(L, 1);
  push_tasks(L);
  int tasks = lua_gettop(L);
  lua_rawgeti(L, tasks, THREADS);
  if (lua_rawgeti(L, -1, (lua_Integer)r->task) != LUA_TTHREAD) {
    return 0;
  }
  r->found = 1;
  lua_State *co = lua_tothread(L, -1);
  lua_Debug ar;
  int running = lua_status(co) == LUA_OK && lua_getstack(co, 0, &ar);
  if (lua_status(co) != LUA_YIELD && !running) {
    forget(L, tasks, (lua_Integer)r->task);
    r->found = 0;
    return 0;
  }
  luaL_checkstack(L, r->n + 4, "too many task results");
  if (running) {
    lua_createtable(L, r->n, 1);
    for (int i = 0; i < r->n; i++) {
      luakit_internal_push_value(L, &r->values[i]);
      lua_rawseti(L, -2, i + 1);
    }
    lua_pushinteger(L, r->n);
    lua_setfield(L, -2, "n");
    lua_rawgeti(L, tasks, PENDING);
    lua_insert(L, -2);
    lua_rawseti(L, -2, (lua_Integer)r->task);
    return 0;
  }
  luaL_checkstack(co, r->n + 4, "too many task results");
  for (int i = 0; i < r->n; i++) {
    luakit_internal_push_value(L, &r->values[i]);
  }
  lua_xmove(L, co, r->n);
  r->status = drive(r->kit, L, tasks, (lua_Integer)r->task, co, r->n);
  return 0;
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

static luakit_status_t missing(luakit_t *kit, luakit_task_t task, const char *api) {
  if (task > 0 && task <= last_id(kit->L)) {
    kit->status = LUAKIT_ERR_STALE;
    return LUAKIT_ERR_STALE;
  }
  char msg[96];
  snprintf(msg, sizeof(msg), "%s: no task %lld", api, (long long)task);
  return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, msg);
}

luakit_status_t luakit_task_resume(luakit_t *kit, luakit_task_t task,
                                   const luakit_value_t *values, size_t nvalues) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  if (kit->emit_depth == 0) {
    luakit_clear_error(kit);
  }
  if (nvalues > LUAKIT_EVENT_MAX_ARGS || (nvalues && !values) ||
      luakit_internal_check_values(values, nvalues)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT,
                                "luakit_task_resume: invalid values");
  }
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 4)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  resume_t r = {kit, task, values, (int)nvalues, 0, LUAKIT_OK};
  kit->emit_depth++;
  lua_pushcfunction(L, l_resume);
  lua_pushlightuserdata(L, &r);
  int rc = lua_pcall(L, 1, 0, 0);
  kit->emit_depth--;
  if (rc != LUA_OK) {
    return luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  if (!r.found) {
    return missing(kit, task, "luakit_task_resume");
  }
  return r.status;
}

static int l_cancel(lua_State *L) {
  int *found = lua_touserdata(L, 1);
  lua_Integer id = lua_tointeger(L, 2);
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, &k_key) != LUA_TTABLE) {
    return 0;
  }
  int tasks = lua_gettop(L);
  *found = task_alive(L, tasks, id);
  forget(L, tasks, id);
  return 0;
}

luakit_status_t luakit_task_cancel(luakit_t *kit, luakit_task_t task) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  if (!lua_checkstack(kit->L, 4)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  int found = 0;
  lua_pushcfunction(kit->L, l_cancel);
  lua_pushlightuserdata(kit->L, &found);
  lua_pushinteger(kit->L, (lua_Integer)task);
  int rc = lua_pcall(kit->L, 2, 0, 0);
  if (rc != LUA_OK) {
    return luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  return found ? LUAKIT_OK : missing(kit, task, "luakit_task_cancel");
}

void luakit_internal_task_drop_owner(lua_State *L, int owner) {
  owner = lua_absindex(L, owner);
  if (lua_rawgetp(L, LUA_REGISTRYINDEX, &k_key) != LUA_TTABLE) {
    lua_pop(L, 1);
    return;
  }
  int tasks = lua_gettop(L);
  lua_rawgeti(L, tasks, OWNERS);
  lua_pushnil(L);
  while (lua_next(L, tasks + 1)) {
    int mine = lua_rawequal(L, -1, owner);
    lua_pop(L, 1);
    if (mine) {
      forget(L, tasks, lua_tointeger(L, -1));
    }
  }
  lua_settop(L, tasks - 1);
}
