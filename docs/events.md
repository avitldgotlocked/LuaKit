# Events

`#include <luakit/events.h>` (or `<luakit/luakit.h>`).

Lua scripts subscribe callbacks to named events, and the application emits those events
from C. LuaKit stores the callbacks, runs them, reports their errors and releases them.
Which events exist, when they fire and what their arguments mean is entirely the
application's business: LuaKit has no event names of its own.

## Giving Lua `on` and `off`

LuaKit provides two `lua_CFunction`s. The application registers them under whatever
names suit it, usually in its own namespace through the Bindings module:

```c
static const luaL_Reg k_browser[] = {
    {"on", luakit_lua_event_on},
    {"off", luakit_lua_event_off},
    /* ... the application's own functions ... */
    {NULL, NULL},
};
luakit_register_namespace(kit, "browser", k_browser);
```

That is the same `NAME.on(event, fn)` / `NAME.off(handle)` shape spider, silk and lwm use
today.

## Subscribing from Lua

```lua
local h = browser.on("page.loaded", function(url, status, seconds)
  print(string.format("%s: %d in %.2fs", url, status, seconds))
end)

browser.off(h)              --> true; false if it was already removed
browser.off("page.loaded")  --> removes every callback of the event; returns how many
```

- `on(event, function)` returns a handle, a userdata naming that one subscription.
  `tostring(h)` gives `event callback 3 (page.loaded)`, or `(removed)` once it's gone.
- Any number of callbacks can subscribe to one event, including the same function more
  than once (each subscription is separate). A script can subscribe to any number of
  events.
- Event names are one or more parts made of letters, digits, `_` and `-`, joined by
  single dots: `startup`, `page_loaded`, `window.focused`, `message-arrived`. The dots
  are only for the application's own grouping. LuaKit treats the whole name as one
  identifier, so `window` and `window.focused` are unrelated events. Names like
  `""`, `a..b`, `.x` or `a b` are refused, both from Lua and from C.
- Bad arguments raise ordinary Lua errors:
  - a name that isn't a string, or an invalid name: `bad argument #1 to 'on' (invalid event name)`
  - a callback that isn't a function (callable tables aren't accepted)
  - `off` with anything but a handle or an event name: `bad argument #1 to 'off' (event handle or event name expected, got number)`
- Callbacks stay subscribed until they are removed, or until the kit is freed. Their
  return values reach C only through `luakit_event_emit_results` (see Callback
  results), and are ignored otherwise.

### Handles and identifiers

Each subscription gets a number that is unique within its kit and is never reused, even
after removal. The handle carries that number, but it is a userdata with LuaKit's
metatable, so a plain number or table can't stand in for one. Since a handle is a Lua
value, it can't be passed into another kit's Lua state. A stale handle (already removed,
or cleared with its event) makes `off` return `false` and never hits a newer callback.
Two kits each have their own "callback 1", and neither can affect the other.

## Emitting from C

```c
typedef struct {
  luakit_value_type_t type; /* LUAKIT_VALUE_NIL, _STRING, _INTEGER, _NUMBER, _BOOLEAN,
                               _PUSH (arguments only), _OTHER (results only) */
  union {
    const char *string; long long integer; double number; int boolean;
    struct { luakit_push_fn fn; void *data; } push;
  } value;
} luakit_value_t;

luakit_status_t luakit_event_emit(luakit_t *kit, const char *event, const luakit_value_t *args,
                                  size_t nargs);
```

Arguments are an array of tagged values, built with small helpers:

```c
luakit_value_t args[] = {
    luakit_value_string(url),      /* Lua string (copied: the buffer can change afterwards) */
    luakit_value_integer(status),  /* Lua integer */
    luakit_value_number(seconds),  /* Lua float, even for 3.0 */
};
luakit_event_emit(kit, "page.loaded", args, 3);

luakit_event_emit(kit, "startup", NULL, 0);   /* no arguments */
```

`luakit_value_boolean(int)` and `luakit_value_nil()` complete the set. Types are kept
exactly: an integer stays an integer (`math.type` is `"integer"`, and big values aren't
rounded), a number stays a float, and nils are passed in their position (trailing nils
included, so `select('#', ...)` is right).

### The application's own objects as arguments

spider passes tabs, lwm passes clients and silk passes views and messages. These are
userdata or tables only the application knows how to build. `luakit_value_push` takes a
function that pushes such a value:

```c
static void push_tab(lua_State *L, void *data) {
  spider_tab_t *tab = data;
  int *id = lua_newuserdatauv(L, sizeof(int), 0);  /* the application's own userdata */
  *id = tab->id;
  luaL_setmetatable(L, "spider.tab");
}

luakit_value_t args[] = {luakit_value_push(push_tab, tab), luakit_value_string(url)};
luakit_event_emit(kit, "load-started", args, 2);
```

- The function is called once per callback, just before that callback runs, with the
  kit's Lua state.
- It runs inside a protected call, so it may use any Lua API function, including ones
  that raise errors. If it raises, the emit stops and returns the error, which is
  reported like any other.
- It should push exactly one value. If it pushes nothing, the argument is `nil`; extra
  values are dropped.

| Status | When |
|---|---|
| `LUAKIT_OK` | Every callback ran without error, or the event has no callbacks |
| `LUAKIT_ERR_RUNTIME` | At least one callback raised an error (the last one's status) |
| `LUAKIT_ERR_MEMORY` | Out of memory, in a callback or while dispatching |
| `LUAKIT_ERR_ARGUMENT` | NULL kit, invalid event name, `nargs > 0` with NULL `args`, a NULL string or push function, an unknown type or `LUAKIT_VALUE_OTHER`, or more than `LUAKIT_EVENT_MAX_ARGS` (64) arguments. Nothing runs. |

Emitting an event that nobody subscribed to is normal and cheap, and returns `LUAKIT_OK`.

## Callback results

```c
typedef int (*luakit_result_fn)(luakit_t *kit, const luakit_value_t *values, size_t nvalues,
                                void *data);

luakit_status_t luakit_event_emit_results(luakit_t *kit, const char *event,
                                          const luakit_value_t *args, size_t nargs,
                                          luakit_result_fn on_result, void *data);
```

`luakit_event_emit_results` is `luakit_event_emit` plus a C handler. The handler is called
after each callback that returned normally, with that callback's return values. LuaKit
gives the results no meaning of its own: whether `false` cancels something or the first
string wins is up to the handler, so spider and silk can each keep their own rules:

```c
/* spider: any false vetoes, the first string replaces the URL; all hooks run */
static int on_link(luakit_t *kit, const luakit_value_t *v, size_t n, void *data) {
  link_t *l = data;
  if (n > 0 && v[0].type == LUAKIT_VALUE_BOOLEAN && !v[0].value.boolean) {
    l->veto = 1;
  } else if (n > 0 && v[0].type == LUAKIT_VALUE_STRING && !l->url[0]) {
    snprintf(l->url, sizeof(l->url), "%s", v[0].value.string);   /* copy it */
  }
  return LUAKIT_EVENT_CONTINUE;
}

/* silk: the first boolean decides, and the rest don't run */
static int on_pre_send(luakit_t *kit, const luakit_value_t *v, size_t n, void *data) {
  if (n > 0 && v[0].type == LUAKIT_VALUE_BOOLEAN) {
    *(int *)data = v[0].value.boolean ? 1 : -1;
    return LUAKIT_EVENT_STOP;
  }
  return LUAKIT_EVENT_CONTINUE;
}
```

| Question | Answer |
|---|---|
| Order | Callbacks run, and the handler is called, in subscription order. |
| How many values | `nvalues` is exactly what the callback returned: `return` or falling off the end gives 0, `return nil` gives 1 (a NIL), `return a, b, c` gives 3. At most `LUAKIT_EVENT_MAX_ARGS` (64) are delivered; any further ones are dropped. |
| Types | Strings, integers (`LUAKIT_VALUE_INTEGER`), floats (`_NUMBER`, so `3.0` stays a float), booleans, nil. Anything else (a table, function, userdata or coroutine) arrives as `LUAKIT_VALUE_OTHER`, with `value.string` holding the type name (`"table"`). Nothing is converted. |
| Different callbacks, different types | Each call of the handler is independent. One callback may return a string and the next a boolean; the handler sees both and decides. |
| Stopping | The handler returns `LUAKIT_EVENT_STOP` to run no further callbacks of this emit, or `LUAKIT_EVENT_CONTINUE` to go on. |
| Errors | A callback that fails is reported as usual (`on_error`, the return status). The handler isn't called for it, and dispatch goes on with the next callback. |
| No callbacks | The handler is never called. Its `data` keeps whatever defaults the application put there. |
| NULL handler | Exactly `luakit_event_emit`: results are dropped. |

`value.string` points at the Lua string while it is still on the Lua stack, and is valid
until the handler returns, so copy anything you keep. (`LUAKIT_VALUE_OTHER` type names
are static strings.)

The handler may call LuaKit functions, including another emit (a nested dispatch with
its own results). It must not free the kit.

### Removing callbacks from C

```c
luakit_status_t luakit_event_clear(luakit_t *kit, const char *event); /* NULL: every event */
```

This is useful before reloading the scripts that subscribed, so their callbacks aren't
registered twice:

```c
luakit_event_clear(kit, NULL);
luakit_run_file(kit, init_lua);
```

## Dispatch order

1. When `luakit_event_emit` starts, it takes a snapshot of the event's callback list.
2. It runs them in the order they subscribed, each in its own protected call
   (`lua_pcall`), with the arguments pushed fresh for each one.
3. Just before each call it checks again that the callback is still subscribed.

That gives these rules for changes made while an event is being dispatched:

| During dispatch, a callback... | Effect |
|---|---|
| removes itself | It finishes this run and never runs again. |
| removes a callback that hasn't run yet (`off(h)`, `off(name)`, `luakit_event_clear`) | That callback is skipped. |
| removes one that already ran | No effect on this dispatch. |
| subscribes a new callback, even to the same event | It runs from the next emit on, not in this one. |

## Errors

A callback that raises an error doesn't stop the others. Each failure is reported
through LuaKit's normal error mechanism as it happens:

- `on_error(kit, status, message, data)` is called once per failing callback;
- `luakit_error(kit)` / `luakit_status(kit)` describe the last failure;
- `luakit_event_emit` returns that last failure's status.

The message starts by naming the event, the callback's number, and where the function
was defined, followed by Lua's message (and a traceback if `traceback` is on):

```
event 'page.loaded', callback 5 (init.lua:31): init.lua:33: cannot parse https://broken.example
stack traceback:
        [C]: in global 'error'
        init.lua:33: in function <init.lua:31>
        [C]: in ?
```

(The exact traceback lines differ a little between Lua 5.4 and 5.5.)

A C function used as a callback is named by where Lua says it is (`[C]`). Error values
that aren't strings (`error({})`, `error()`) are still described, as in Core.

If `luakit_event_emit` returns `LUAKIT_OK`, every callback succeeded.

## Reentrancy

- A callback may call an application function that emits another event, or the same
  one. The inner emit takes its own snapshot and runs its callbacks to completion before
  the outer callback continues.
- An inner emit reports its errors to `on_error` and returns them to its caller, the
  application's C function. The outer emit returns the status of its own callbacks, so
  an outer callback that went on normally counts as a success. The outermost emit
  doesn't clear an inner failure from `luakit_error()`, so after the whole dispatch it
  still holds the most recent failure.
- Runaway recursion (an event whose callback unconditionally emits it again) stops at
  Lua's C-stack limit of about 200 nested calls, and shows up as an ordinary callback
  error (`C stack overflow`).
- The application may emit while Lua is running, from inside a C function that Lua
  called, including from inside a coroutine. The callbacks run on the kit's main Lua
  state, in their own protected calls.
- Don't free the kit from inside a callback or from `on_error`.

## Threads

Lua states aren't thread-safe, and LuaKit adds no locking. A kit, its configuration and
its event callbacks belong to the thread that uses the kit, normally the application's
UI or main-loop thread. Emit only from that thread. A worker thread with a result to
report hands it to the owning thread first (spider and silk already do this with
`g_idle_add`), and the owning thread emits. Separate kits can live on separate threads.

## Lifetime and storage

- Callbacks are stored in the kit's Lua registry, in one LuaKit table, keyed by their
  number. No raw stack indices or `lua_State` pointers are kept anywhere.
- A callback is released as soon as it is removed (`off`, `off(name)`,
  `luakit_event_clear`), and the garbage collector frees it together with its upvalues.
  Handles don't keep a callback alive. Dropping a handle leaves the callback subscribed;
  it just can't be removed individually any more (`off(name)` still works).
- `luakit_free` closes the state, which releases every remaining callback and runs their
  upvalues' `__gc` metamethods.
- Subscribe/unsubscribe cycles don't grow memory: empty per-event lists are dropped.

## Callbacks of plugins

Every callback records an owner: the plugin that subscribed it, or nobody (the
application). Unloading a plugin, or a failed load, removes exactly the callbacks it
owns. The rules for deciding the owner are in [plugin.md](plugin.md#which-callbacks-belong-to-a-plugin).
`off`, `off(name)` and `luakit_event_clear` work regardless of the owner. An application
that never uses the Plugins module sees no difference.

Code of a plugin that has been unloaded but is still running can't subscribe: `on`
raises `plugin 'x' is not loaded: it cannot subscribe to events`. That happens when a
plugin unloads itself from one of its callbacks, or when the application calls a
function the plugin handed it earlier. Without this rule, such a callback would belong
to a plugin that has already been cleaned up, and would never be removed.

## Declared events

```c
luakit_status_t luakit_event_declare(luakit_t *kit, const char *event);
luakit_status_t luakit_event_set_strict(luakit_t *kit, int strict);
int luakit_lua_event_list(lua_State *L);
```

An application can declare the events it emits. That has two uses:

- In strict mode, `on` refuses names that weren't declared, so a typo in a plugin
  fails at once instead of subscribing to an event that never comes:
  `bad argument #1 to 'on' (unknown event 'tab_openned')`. Strict mode is off by
  default; `luakit_event_set_strict(kit, 1)` turns it on, and also declares
  `theme_changed`, which LuaKit emits itself.
- `luakit_lua_event_list` is a Lua function, registered like `on`, that returns the
  declared names as a sorted list, for a plugin author's console or documentation.

```c
static const char *const k_events[] = {"tab_opened", "tab_closed", "load_finished", NULL};
for (int i = 0; k_events[i]; i++) {
  luakit_event_declare(kit, k_events[i]);
}
luakit_event_set_strict(kit, 1);
```

```lua
for _, name in ipairs(app.events()) do print(name) end
```

Declaring a name twice is fine. Names follow the same rules as everywhere else
(`invalid event name` otherwise). Subscriptions made before strict mode was turned on
stay, and turning it off again accepts any name. `luakit_event_emit` doesn't check
declarations, so the application stays free to emit what it wants.

## Not covered yet

- Strings are NUL-terminated, both as arguments and as results. A string with embedded
  NULs can be passed as an argument through `LUAKIT_VALUE_PUSH` (`lua_pushlstring`).
- No once-only subscription (`once`), priorities or wildcard events. A callback that
  removes itself covers `once`.
- Emits from C are never checked against the declared names (see below).
