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

## Not covered yet

- Registered functions get no upvalues or context pointer, so a binding that needs its
  application object has to find it some other way (the three apps use their own
  statics today).
- There are no userdata or metatable helpers (spider's tab objects, lwm's clients), and
  no constants or non-function fields (`app.version = "1.0"`). Set these up on
  `luakit_state()` directly.
