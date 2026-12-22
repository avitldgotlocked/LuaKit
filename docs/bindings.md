# Bindings

`#include <luakit/bindings.h>` (or `<luakit/luakit.h>`). This header includes `<lua.h>`
and `<lauxlib.h>`, because bindings are written with Lua's own C API.

LuaKit puts the application's C functions into a kit's Lua state. The functions
themselves are ordinary `lua_CFunction`s. LuaKit does not wrap argument reading or result
pushing: use `luaL_check*`, `luaL_opt*`, `lua_to*` and `lua_push*` as usual.

## Registering

```c
luakit_status_t luakit_register_function(luakit_t *kit, const char *name, lua_CFunction fn);
luakit_status_t luakit_register_functions(luakit_t *kit, const luaL_Reg *functions);
luakit_status_t luakit_register_namespace(luakit_t *kit, const char *ns,
                                          const luaL_Reg *functions);
```

```c
static int l_print_message(lua_State *L) {
  printf("%s\n", luaL_checkstring(L, 1));
  return 0;
}

static const luaL_Reg k_app[] = {
    {"version", l_version},
    {"clamp", l_clamp},
    {NULL, NULL},
};

luakit_register_function(kit, "print_message", l_print_message); /* print_message(...) */
luakit_register_functions(kit, k_app);                            /* version(), clamp() */
luakit_register_namespace(kit, "app", k_app);                     /* app.version(), ... */
luakit_register_namespace(kit, "app.path", k_path);               /* app.path.split() */
```

Arrays are Lua's `luaL_Reg`, ending with `{NULL, NULL}`. Existing tables such as spider's
`k_spider`, silk's `k_api` and lwm's `k_lwm_funcs` can be passed as they are.

### Names

- Function names must be Lua identifiers (`[A-Za-z_][A-Za-z0-9_]*`) and not reserved
  words, so Lua code can call them as `name(...)` or `ns.name(...)`.
- A namespace is one or more identifiers joined by dots: `"app"`, `"app.clipboard"`.
- Anything else is refused with `LUAKIT_ERR_ARGUMENT`, as is a NULL name or array.

### Arrays

- Only an entry with a NULL `name` ends the array. An entry with a name but a NULL `func`
  is an error, so a missing function can't silently cut an API short.
- If one entry is invalid, nothing from the array is registered.
- `luakit_register_namespace` accepts `functions == NULL` and then only makes sure the
  table exists.

## What may be replaced

| Already there | Registering a function | Registering a namespace path |
|---|---|---|
| nothing | created | tables created |
| a function (C or Lua) | replaced | conflict |
| a table | conflict | extended; existing fields stay |
| anything else | conflict | conflict |

A conflict returns `LUAKIT_ERR_EXISTS`, names the value (`'app' is already a number
value`), and changes nothing. Every name is checked before anything is written.

- Replacing functions is allowed so an application can override a library function
  (route `print` into its log, for example) or register again after a change.
- Data is never replaced, so an application can't wipe out a user's table or a library
  by accident.
- Any table can be extended, including standard libraries: registering namespace
  `"string"` adds string methods.
- Extending is how to build one namespace from several places (silk fills `silk` from
  both `lua.c` and `lua_ext.c`). Call `luakit_register_namespace` again with the same
  name.

### Other behavior

- A top-level namespace that LuaKit creates is also stored in `package.loaded[ns]`, unless
  something is there already, so `require("app")` returns it. spider and lwm do this today.
- Lookups and writes are raw, so a metatable on `_G` (a "strict mode" script, say) or on
  a namespace is not triggered.

## Errors

Registration failures follow Core. The call returns the status, `luakit_error(kit)` holds
the message, and `on_error` is called. A successful registration clears the previous
error. A NULL kit returns `LUAKIT_ERR_ARGUMENT` without a message, since there is nowhere
to keep one. If memory runs out part way, the result is `LUAKIT_ERR_MEMORY` and some
entries may already be written. The kit stays usable, and repeating the call completes it.

### Errors raised by your C functions

`luaL_error`, `luaL_argerror`, `luaL_argcheck` and a failed `luaL_check*` raise normal
Lua errors:

- Lua code can catch them with `pcall`.
- Otherwise they end the running chunk, and `luakit_run_string` / `luakit_run_file`
  return `LUAKIT_ERR_RUNTIME` with the message and traceback:

  ```
  =config:3: bad argument #2 to 'clamp' (lo is greater than hi)
  ```

  A direct call is named by its field (`'clamp'`). A function called with no name at the
  call site (passed to `pcall`, or stored in a local) is found in `package.loaded` and
  shown as `'app.clamp'`.

They can't crash the application as long as Lua is only entered through protected calls.
`luakit_run_*` always are. If the application calls Lua itself through `luakit_state()`,
it should use `lua_pcall`, never `lua_call`.

Don't use `longjmp`, and don't return a wrong result count, to get out of a binding.
Raise an error instead.

## Reading arguments and returning results

| In Lua | Read in C | Return from C |
|---|---|---|
| string | `luaL_checkstring(L, i)`, `luaL_optstring(L, i, def)` | `lua_pushstring`, `lua_pushfstring`, `luaL_Buffer` |
| integer | `luaL_checkinteger(L, i)` (refuses 2.5) | `lua_pushinteger` |
| number | `luaL_checknumber(L, i)` | `lua_pushnumber` |
| boolean | `lua_toboolean(L, i)` (only nil and false are false) | `lua_pushboolean` |
| several | (not applicable) | push each, `return n` |

Lua converts where it normally does: `"8"` reads as the integer 8, and `7` reads as the
string `"7"`.

## Context for bindings

```c
luakit_status_t luakit_register_functions_data(luakit_t *kit, const luaL_Reg *functions,
                                               void *data);
luakit_status_t luakit_register_namespace_data(luakit_t *kit, const char *ns,
                                               const luaL_Reg *functions, void *data);
void *luakit_binding_data(lua_State *L);
```

These work like `luakit_register_functions` and `luakit_register_namespace`, and also
give every function in the array the pointer `data`. Inside the function,
`luakit_binding_data(L)` returns it. The application's state object can then reach its
bindings without a global:

```c
static int l_open_tab(lua_State *L) {
  spider_t *app = luakit_binding_data(L);
  spider_open_tab(app, luaL_checkstring(L, 1));
  return 0;
}

luakit_register_namespace_data(kit, "spider", k_spider_fns, app);
```

The pointer is stored as the function's first upvalue (a light userdata). LuaKit never
frees or reads it. A function registered without data gets NULL from
`luakit_binding_data`. Don't call it from a function you registered some other way with
upvalues of your own, since it would read your first upvalue.

## Constants

```c
typedef struct {
  const char *name;
  luakit_value_t value;
} luakit_constant_t;

luakit_status_t luakit_register_constants(luakit_t *kit, const char *ns,
                                          const luakit_constant_t *constants);
```

`constants` ends with an entry whose `name` is NULL. Each value is a `luakit_value_t`,
the same type event arguments use (`events.md`): a string, an integer, a number, a
boolean, or `LUAKIT_VALUE_PUSH` for anything the application pushes itself. `ns` is a
namespace as for `luakit_register_namespace`, created when missing, or NULL for globals.

```c
static const luakit_constant_t k_load_states[] = {
  {"STARTED", {LUAKIT_VALUE_INTEGER, {.integer = 0}}},
  {"FINISHED", {LUAKIT_VALUE_INTEGER, {.integer = 2}}},
  {NULL},
};
luakit_register_constants(kit, "spider.load", k_load_states);
```

```lua
if state == spider.load.FINISHED then ... end
```

A constant may replace a value that is nil, or another constant (a string, number or
boolean), so registering the same list twice is fine. It's refused with
`LUAKIT_ERR_EXISTS` if the name holds a table or a function. The values are ordinary
table fields, so Lua code can change them; LuaKit doesn't make them read-only.

## Userdata classes

```c
luakit_status_t luakit_class_define(luakit_t *kit, const char *name, const luaL_Reg *methods,
                                    const luaL_Reg *metamethods, void *data);
void *luakit_class_new(lua_State *L, const char *name, size_t size);
void *luakit_class_check(lua_State *L, int index, const char *name);
void *luakit_class_test(lua_State *L, int index, const char *name);
```

A class is a metatable in the registry, named like an event (`spider.tab`), the same
thing `luaL_newmetatable` makes. `methods` go into its `__index` table, so Lua calls
them as `tab:reload()`. `metamethods` are set on the metatable itself and must start
with `__` (`__gc`, `__tostring`, `__eq`, `__close`); `__index` isn't allowed there when
`methods` is given. Both arrays may be NULL, and `data` is handed to all of their
functions as above.

Defining a class again adds to it: new functions are set and existing ones replaced,
so an application can define the core methods in one place and add more elsewhere.

```c
typedef struct { int id; } tab_ref_t;

static int l_tab_reload(lua_State *L) {
  tab_ref_t *t = luakit_class_check(L, 1, "spider.tab");
  spider_t *app = luakit_binding_data(L);
  spider_tab_reload(app, t->id);
  return 0;
}

static const luaL_Reg k_tab_methods[] = {{"reload", l_tab_reload}, {NULL, NULL}};
luakit_class_define(kit, "spider.tab", k_tab_methods, k_tab_meta, app);

static void push_tab(lua_State *L, int id) {
  tab_ref_t *t = luakit_class_new(L, "spider.tab", sizeof(*t));
  t->id = id;
}
```

- `luakit_class_new` pushes a new userdata of `size` bytes, zero-filled, with the
  class's metatable, and returns its memory. It raises a Lua error if the class wasn't
  defined, so call it from Lua-called code or under a pcall (an event argument of type
  `LUAKIT_VALUE_PUSH` is fine).
- `luakit_class_check` is `luaL_checkudata`: it returns the memory or raises
  `bad argument #1 (spider.tab expected, got table)`.
- `luakit_class_test` returns NULL instead of raising.
- The userdata has one user value, free for the application (`lua_setiuservalue`).
- Holding a pointer to an application object in a userdata that Lua may keep after
  the object is gone is the usual hazard. Storing an id (as above) or clearing the
  pointer when the object dies avoids it.

## Not covered yet

- Classes have no inheritance helper. A class can still use another's methods by
  registering the same functions.
- Constants aren't read-only.
