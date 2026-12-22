# Core

`#include <luakit/core.h>` (or `<luakit/luakit.h>`).

## Lifecycle

```c
luakit_options_t opts;
luakit_options_init(&opts);        /* always start from the defaults */
opts.libs = LUAKIT_LIB_SAFE;       /* optional changes */
luakit_t *kit = luakit_new(&opts); /* NULL: out of memory */
...
luakit_free(kit);                  /* NULL is fine */
```

- `luakit_new` copies the options, so the struct can be a local.
- The caller owns the kit. The `lua_State` inside belongs to the kit: never `lua_close` it.
- To start over completely, free the kit and make a new one (what spider's and silk's
  `:config-source` and lwm's reload do today). To reload only the configuration file,
  see [config.md](config.md).

### Options

| Field | Default | Meaning |
|---|---|---|
| `libs` | `LUAKIT_LIB_ALL` | Which standard libraries to open |
| `traceback` | `1` | Add a stack traceback to runtime error messages |
| `on_error` / `error_data` | `NULL` | Called after every failed call (see Errors) |
| `alloc` / `alloc_data` | `NULL` (realloc/free) | Allocator for the state and for LuaKit's own memory |

`libs` is a mask of `LUAKIT_LIB_BASE`, `PACKAGE`, `COROUTINE`, `TABLE`, `IO`, `OS`,
`STRING`, `MATH`, `UTF8` and `DEBUG`. `LUAKIT_LIB_SAFE` is base, coroutine, table, string,
math and utf8, so it has no files, processes, `require` or debug access.
`LUAKIT_LIB_NONE` opens nothing.

## Running code

```c
luakit_status_t luakit_run_string(luakit_t *kit, const char *code, const char *chunk);
luakit_status_t luakit_run_file(luakit_t *kit, const char *path);
```

`chunk` names a string in messages, as Lua does it: `"=prelude"` shows as `prelude:3:`,
and `"@path"` shows as a file name. NULL gives `"=luakit"`. Both functions accept source
text only and refuse precompiled bytecode. Return values from the chunk are dropped, and
the Lua stack is left exactly as it was.

Paths are UTF-8 on every platform, Windows included (see building.md), and the same holds
for every file LuaKit loads: configuration, themes and plugins. A file may start with a
UTF-8 byte-order mark and a `#!` line, which are skipped without changing line numbers,
as Lua's own `dofile` does.

## Errors

Every run returns a status, and on failure keeps the message:

| Status | Cause |
|---|---|
| `LUAKIT_OK` | Success; `luakit_error()` returns `""` |
| `LUAKIT_ERR_SYNTAX` | The chunk did not compile (`name:line: reason`) |
| `LUAKIT_ERR_RUNTIME` | It raised an error (with a traceback if enabled) |
| `LUAKIT_ERR_FILE` | The file could not be opened or read |
| `LUAKIT_ERR_MEMORY` | An allocation failed |
| `LUAKIT_ERR_ARGUMENT` | A required argument was NULL or malformed (a NULL kit is only reported by the return value) |
| `LUAKIT_ERR_EXISTS` | A registration would replace a value it may not (see bindings.md) |
| `LUAKIT_ERR_MISSING` | A configuration or theme value is not set. This doesn't count as a failure, so there is no message and no `on_error` call (see config.md) |
| `LUAKIT_ERR_TYPE` | A configuration or theme value, the `config` table, a theme file's result or a plugin metadata field has the wrong type |
| `LUAKIT_ERR_NOT_FOUND` | No plugin with that id, or a required plugin is missing (see plugin.md) |
| `LUAKIT_ERR_PLUGIN` | A plugin can't be loaded or unloaded: disabled, invalid id or entry, circular or failed requirement, required by another (see plugin.md) |
| `LUAKIT_ERR_STALE` | A function reference or task is gone: it was freed, it finished, or its plugin was unloaded. Like `MISSING`, this has no message and no `on_error` call (see callbacks.md) |

- `luakit_error(kit)` is the message of the most recent call on the kit: a run, a
  registration (see [bindings.md](bindings.md)), a configuration or theme load or
  lookup (see [config.md](config.md), [theme.md](theme.md)), an event emit (see
  [events.md](events.md)), or a plugin operation (see [plugin.md](plugin.md)). It
  belongs to the kit and stays valid until the next such call, `luakit_clear_error()` or
  `luakit_free()`.
- `luakit_status(kit)` is the status of that same call.
- `luakit_status_name(status)` gives a fixed label such as `"syntax error"`.
- `on_error(kit, status, message, data)` is the place to forward messages into the
  application's own log or status bar (`spider_message`, `silk_message`, `lwm_warn`).
  It must not free the kit.
- Error values that aren't strings are still described: tables go through `__tostring` (or
  `table: 0x...`) when tracebacks are on, and are named by type when they are off.

## Memory

Everything that allocates inside Lua runs under `lua_pcall`, so a failed allocation comes
back as `LUAKIT_ERR_MEMORY` and never reaches Lua's panic handler. `luakit_new` returns
NULL if creating the state or opening a library runs out of memory, and frees whatever it
had allocated. The kit struct and error strings use the configured allocator too, so a
custom allocator sees every byte. LuaKit was tested with an allocator that fails at
every possible point, checking that nothing crashes or leaks.

## The raw state

```c
struct lua_State *luakit_state(luakit_t *kit);
```

Functions, constants and userdata classes are best registered through the Bindings
module. Anything else can be set up on this state directly. Include `<lua.h>` to use
it, and leave the stack balanced.

## Depth

```c
int luakit_depth(const luakit_t *kit);
```

The number of LuaKit calls into Lua that are running right now: 0 when the application
is in its own code, 1 inside a `luakit_run_string`, an event callback or a task, 2 when
that callback triggered another emit, and so on. An application function that Lua
called can use it to tell whether it is safe to do something drastic now, or whether
it should defer it until the outermost call returns:

```c
static int l_reload_config(lua_State *L) {
  if (luakit_depth(app.kit) > 1) {        /* called from a callback inside a callback */
    app.reload_pending = 1;               /* do it from the main loop instead */
    return 0;
  }
  ...
}
```

Unloading a plugin from inside its own callback is already safe without this (see
plugin.md), as is emitting from inside a callback (see events.md).

## Versions

```c
#define LUAKIT_VERSION_MAJOR 1                 /* of the headers you compile with */
#define LUAKIT_VERSION_MINOR 0
#define LUAKIT_VERSION_PATCH 1
#define LUAKIT_VERSION_STRING "1.0.1"

const char *luakit_version(void);              /* of the library you link with */
const char *luakit_lua_version(void);          /* "Lua 5.4" or "Lua 5.5" */
luakit_status_t luakit_version_satisfies(const char *version, const char *constraint,
                                         int *ok);
```

`luakit_version_satisfies` is the version check plugins use (see plugin.md for the
constraint syntax), available to the application for its own purposes.

LuaKit follows semantic versioning from 1.0.0. Within 1.x, public functions, types and
constants are only added, never changed or removed, and statuses are only appended to
`luakit_status_t`. A shared libluakit.so has the soname libluakit.so.1.

## Threads

LuaKit adds no locking and has no global mutable state.

- A kit, with its Lua state, configuration, theme, event callbacks and plugins, belongs
  to the thread that uses it, normally the application's main or UI thread. Every
  `luakit_*` call on the kit and every C function Lua calls runs on that thread.
- Separate kits share nothing, so they may live on different threads at the same time.
- `luakit_color_parse`, `luakit_version_satisfies`, `luakit_version`,
  `luakit_lua_version` and `luakit_status_name` touch no kit and are safe on any thread.
- A worker thread with something to report hands the result to the kit's thread (spider
  and silk do this with `g_idle_add`), and that thread emits the event.
