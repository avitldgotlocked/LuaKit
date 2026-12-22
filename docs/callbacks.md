# Function references and tasks

`#include <luakit/ref.h>` and `<luakit/task.h>` (or `<luakit/luakit.h>`).

Events cover callbacks that the application calls for everyone at once. Two other
patterns come up in an application with a Lua API: C keeps one particular Lua function
and calls it later (a timer, a key binding, a context menu entry), and Lua code wants to
wait for something that C answers later (a script's result from a web page). This page
covers both.

## Function references

```c
typedef long long luakit_ref_t;

luakit_ref_t luakit_ref_new(lua_State *L, int index);
luakit_status_t luakit_ref_call(luakit_t *kit, luakit_ref_t ref, const luakit_value_t *args,
                                size_t nargs, luakit_result_fn on_result, void *data);
luakit_status_t luakit_ref_push(luakit_t *kit, luakit_ref_t ref);
int luakit_ref_valid(luakit_t *kit, luakit_ref_t ref);
const char *luakit_ref_owner(luakit_t *kit, luakit_ref_t ref);
void luakit_ref_free(luakit_t *kit, luakit_ref_t ref);
```

`luakit_ref_new` keeps the function at `index` and returns a number for it, from inside
the C function that Lua called:

```c
static int l_add_timer(lua_State *L) {
  int ms = (int)luaL_checkinteger(L, 1);
  luaL_checktype(L, 2, LUA_TFUNCTION);
  luakit_ref_t fn = luakit_ref_new(L, 2);
  if (!fn) {
    return luaL_error(L, "cannot keep the timer's function");
  }
  app_timer_start(ms, fn);
  return 0;
}

static void on_timer(luakit_ref_t fn) {
  if (luakit_ref_call(app.kit, fn, NULL, 0, NULL, NULL) == LUAKIT_ERR_STALE) {
    app_timer_stop_for(fn);               /* its plugin was unloaded */
  }
}
```

- The reference records its owner: the plugin whose code made it, by the same rules as
  event callbacks (plugin.md), or nobody. `luakit_ref_owner` returns that plugin's id,
  or NULL for the application's own.
- When that plugin is unloaded, or fails to load, its references are dropped with its
  callbacks. Calling one afterwards returns `LUAKIT_ERR_STALE` and runs nothing. The
  application can stop its timer then, or let the unload handler stop it earlier.
- `luakit_ref_call` calls the function with `args` (the `luakit_value_t` arguments of
  events.md, up to `LUAKIT_EVENT_MAX_ARGS`) and hands its results to `on_result`, if
  given, exactly as an emit does for one callback. The function runs as its owner, so
  `luakit_plugin_current` and `on` inside it work as in that plugin's event callbacks.
- An error in the function is reported like an event callback's, through `on_error` and
  `luakit_error()`, with the prefix `function reference 7 (main.lua:12): `.
- `luakit_ref_push` pushes the function on `luakit_state(kit)`, for an application that
  wants to call it with Lua's API itself.
- `luakit_ref_free` releases it. The function and its upvalues are collected normally
  then. Freeing a reference that is already gone does nothing.
- `luakit_ref_new` returns 0 if the value isn't a function, if it runs out of memory,
  or if it's called from the code of a plugin that is no longer loaded. 0 is never a
  valid reference.

| Status of `call` and `push` | When |
|---|---|
| `LUAKIT_OK` | the function ran (or was pushed) |
| `LUAKIT_ERR_STALE` | the reference was freed or its plugin unloaded. Not an error: no message, no `on_error` |
| `LUAKIT_ERR_ARGUMENT` | the number was never a reference, or the arguments are invalid |
| `LUAKIT_ERR_RUNTIME`, `LUAKIT_ERR_MEMORY` | the function failed, as reported |

References are numbers, not pointers, and are never reused within a kit, so a stale
number can't call the wrong function. They are stored in the kit's registry and freed
by `luakit_free`.

## Tasks

A task is a Lua function running as a coroutine, which can stop and wait until the
application answers. The application gives Lua `async`, and its own functions that
wait:

```c
static const luaL_Reg k_spider[] = {
  {"async", luakit_lua_async},
  {NULL, NULL},
};

static int l_tab_eval_wait(lua_State *L) {
  tab_ref_t *tab = luakit_class_check(L, 1, "spider.tab");
  const char *script = luaL_checkstring(L, 2);
  luakit_task_t task = luakit_task_current(L);
  if (!task) {
    return luaL_error(L, "eval_wait must be called inside spider.async");
  }
  spider_eval_async(tab->id, script, on_eval_done, (void *)(intptr_t)task);
  return lua_yield(L, 0);
}

static void on_eval_done(const char *result, void *data) {
  luakit_task_t task = (luakit_task_t)(intptr_t)data;
  luakit_value_t v = luakit_value_string(result);
  luakit_task_resume(app.kit, task, &v, 1);
}
```

```lua
spider.async(function()
  local title = tab:eval_wait("document.title")
  spider.notify("title: " .. title)
end)
```

```c
int luakit_lua_async(lua_State *L);
luakit_task_t luakit_task_current(lua_State *L);
luakit_status_t luakit_task_resume(luakit_t *kit, luakit_task_t task,
                                   const luakit_value_t *values, size_t nvalues);
luakit_status_t luakit_task_cancel(luakit_t *kit, luakit_task_t task);
```

- `async(fn, ...)` starts `fn(...)` at once, as a new task, and returns when it waits
  for the first time or finishes. It returns nothing.
- A binding that waits gets the task with `luakit_task_current(L)`, which is 0 outside
  a task, starts its work, and returns `lua_yield(L, 0)`.
- `luakit_task_resume` continues the task. `values` become the results of the call that
  waited, here the return value of `eval_wait`. The task runs until it waits again or
  finishes, and then `resume` returns.
- The answer may come before the binding has yielded, when the application's work
  finishes at once and calls `luakit_task_resume` from inside the binding. LuaKit keeps
  the values and continues the task as soon as it yields.
- A task runs as the plugin that started it. Unloading that plugin drops its tasks:
  resuming one returns `LUAKIT_ERR_STALE`, and the rest of its function never runs.
- `luakit_task_cancel` drops a task the same way, for work the application abandons
  (a tab that closed).
- Errors in a task are reported through `on_error` with the prefix `task 3: ` and a
  traceback of the task. After a `resume`, the status and `luakit_error()` say so too.
  An error before the first wait is reported the same way, and `async` returns normally,
  so the code that started the task goes on, as after a failed event callback.
- A task that waits forever, because the application never answers, stays in memory
  until it's cancelled, its plugin is unloaded, or the kit is freed.

| Status of `resume` and `cancel` | When |
|---|---|
| `LUAKIT_OK` | the task continued (or was dropped) |
| `LUAKIT_ERR_STALE` | it finished, failed, was cancelled, or its plugin was unloaded. No message |
| `LUAKIT_ERR_ARGUMENT` | the number was never a task, or the values are invalid |
| `LUAKIT_ERR_RUNTIME`, `LUAKIT_ERR_MEMORY` | the task failed after continuing, as reported |

`coroutine.wrap` and `coroutine.resume` inside a task work as usual, but a binding that
waits must be called from the task's own coroutine, not from a coroutine the task made
itself; `luakit_task_current` returns 0 there.

## Threads

As everywhere in LuaKit, call these functions from the thread that owns the kit. An
answer that arrives on a worker thread is handed to the owning thread first, which then
calls `luakit_task_resume` or `luakit_ref_call`.
