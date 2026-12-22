# Configuration

`#include <luakit/config.h>` (or `<luakit/luakit.h>`).

The application's configuration is written as a Lua file. LuaKit runs it, keeps the table it
builds, and lets the application read values by dotted path, with the application's own
defaults. LuaKit doesn't know what any key means: the schema belongs to the application.

## A configuration file

```lua
-- ~/.config/term/config.lua
local dark = { background = "#1e1e2e", foreground = "#cdd6f4" }

config = {
  shell = os.getenv("SHELL") or "/bin/sh",
  appearance = {
    font = "monospace",
    font_size = 13,
    opacity = 0.95,
    show_titlebar = false,
    colors = dark,
  },
  keys = {
    ["ctrl+shift+c"] = "copy",
    ["ctrl+shift+v"] = "paste",
  },
}

config.appearance.font_size = 14 -- adding or changing keys afterwards works too
```

`config` exists before the file runs, as an empty table. So a file can assign the whole
table, set single keys (`config.x = 1`), or do both.

A file may instead return its table, the way lwterm's and lwm's theme files do:

```lua
return {
  font = { family = "monospace", size = 11 },
  colors = { background = "#1a1b26" },
}
```

The rule is:

- If the file returns a value, that value is the configuration, and it must be a table.
  `config` is then ignored.
- If it returns nothing (or `nil`), `config` is used.

## Loading

```c
luakit_status_t luakit_config_load(luakit_t *kit, const char *path);
luakit_status_t luakit_config_load_string(luakit_t *kit, const char *code, const char *chunk);
```

`load_string` takes source text. `chunk` names it in messages, the same way as in
`luakit_run_string`, and NULL means `"=config"`. It's meant for a configuration built into
the program, used as a fallback:

```c
if (luakit_config_load(kit, path) != LUAKIT_OK) {
  /* luakit_error(kit) / on_error explain why */
  luakit_config_load_string(kit, k_builtin_config, "=builtin");
}
```

| Status | When |
|---|---|
| `LUAKIT_OK` | The file ran and returned a table, or left `config` a table. That table is now the configuration. |
| `LUAKIT_ERR_FILE` | The file is missing or can't be read. |
| `LUAKIT_ERR_SYNTAX` | The file doesn't compile. |
| `LUAKIT_ERR_RUNTIME` | The file raised an error. The message has a traceback when tracebacks are on. |
| `LUAKIT_ERR_TYPE` | The file ran, but returned something other than a table (`returned a string value, expected a table`), or returned nothing and left `config` as something other than a table (`config is a string value, expected a table`). |
| `LUAKIT_ERR_ARGUMENT` | `kit`, `path` or `code` is NULL. |
| `LUAKIT_ERR_MEMORY` | Out of memory. |

These are the same statuses, messages and `on_error` calls as `luakit_run_file`. Only
source text is accepted, never bytecode.

### Where the file runs: isolation

The file runs in the kit's Lua state, but with its own environment table:

- Reading a name the file didn't set falls through to the globals, so `string`, `math`,
  `os.getenv`, `require` and functions registered with the Bindings module all work.
- Assigning a global (`theme = "dark"`, `function helper() end`) stores it in that
  environment instead of `_G`. A config file therefore can't overwrite the application's
  globals, its registered functions or its namespaces by accident, and a global `config`
  in `_G` is left alone too.
- When the file finishes, its `config` table is kept in the Lua registry. Other Lua code
  can't reach it there. C reads it through the functions below, and Lua scripts read
  copies of it through `luakit_lua_config_get` (see [From Lua](#from-lua)). Everything
  else the file defined is dropped.

The separate environment only keeps names apart. A file can still change `_G` on purpose
(`_G.x = 1`) and call anything the state offers. To limit what a file can do, open fewer standard
libraries (`luakit_options_t.libs = LUAKIT_LIB_SAFE`), or use a separate kit for the
configuration.

Each kit has one configuration, and kits are independent of each other.

## Reading values

There are two kinds of lookup. The simpler one takes a default:

```c
const char *luakit_config_get_string(luakit_t *kit, const char *path, const char *fallback);
long long luakit_config_get_integer(luakit_t *kit, const char *path, long long fallback);
double luakit_config_get_number(luakit_t *kit, const char *path, double fallback);
int luakit_config_get_boolean(luakit_t *kit, const char *path, int fallback);
```

```c
const char *shell = luakit_config_get_string(kit, "shell", "/bin/sh");
long long size = luakit_config_get_integer(kit, "appearance.font_size", 12);
double opacity = luakit_config_get_number(kit, "appearance.opacity", 1.0);
int titlebar = luakit_config_get_boolean(kit, "appearance.show_titlebar", 1);
```

The lower one returns a status and writes the value through `out`. Use it when "not set"
must be told apart from "set to the default value", or when a wrong type should be handled
differently from a missing value:

```c
luakit_status_t luakit_config_lookup_string(luakit_t *kit, const char *path, const char **out);
luakit_status_t luakit_config_lookup_integer(luakit_t *kit, const char *path, long long *out);
luakit_status_t luakit_config_lookup_number(luakit_t *kit, const char *path, double *out);
luakit_status_t luakit_config_lookup_boolean(luakit_t *kit, const char *path, int *out);
```

```c
long long tabs;
switch (luakit_config_lookup_integer(kit, "tab_width", &tabs)) {
case LUAKIT_OK:          use(tabs); break;
case LUAKIT_ERR_MISSING: use(8); break;                 /* not in the file */
case LUAKIT_ERR_TYPE:    use(8); warn(luakit_error(kit)); break;
default:                 break;                         /* bad path, out of memory */
}
```

`get_*` calls `lookup_*` and returns `fallback` for any status other than `LUAKIT_OK`.
`luakit_status(kit)` then says why.

| Status | Meaning | Message, `on_error` |
|---|---|---|
| `LUAKIT_OK` | Found, with the right type. Written to `*out`. | none |
| `LUAKIT_ERR_MISSING` | The value, or a table on the way to it, is nil. Also returned when nothing has been loaded yet. | none, since a missing value is normal and the default applies |
| `LUAKIT_ERR_TYPE` | The value, or a value on the path that should be a table, has a different type. | `config 'scrollback' is a string, expected an integer` |
| `LUAKIT_ERR_ARGUMENT` | NULL kit, NULL `out`, or a malformed path. | `invalid config path 'a..b'` |
| `LUAKIT_ERR_MEMORY` | Out of memory. | yes |

`*out` is written only on `LUAKIT_OK`. Each lookup replaces the kit's status and error,
like any other call. So with `on_error` set, every invalid value is reported once, at the
moment it is read, and missing values stay quiet.

### Types

Values are not converted, with these exceptions:

| Wanted | Accepted | Rejected (`LUAKIT_ERR_TYPE`) |
|---|---|---|
| string | Lua strings | numbers (`14` is not `"14"`) and everything else |
| integer | Lua integers; floats with an exact integer value (`14.0`) | `14.5`, `1e300`, the string `"14"` |
| number | any Lua number (integers become `double`) | the string `"1.5"` |
| boolean | `true`, `false` | `0`, `1`, `"false"`, `nil` (missing) |
| table | via `luakit_config_push_table` | anything else |

Integers are `long long`, which can hold every `lua_Integer`. Narrowing to `int` is up to
the application.

### Nested tables and paths

A path is one or more keys joined by dots: `terminal`, `appearance.font_size`,
`keyboard.shortcuts.terminal`. It is parsed like this:

- Each key is any non-empty text without a dot, used as a string key. Spaces,
  dashes and `+` are fine (`keys.ctrl+shift+c` reaches `config.keys["ctrl+shift+c"]`).
- `""`, `"."`, `".a"`, `"a."` and `"a..b"` are malformed: `LUAKIT_ERR_ARGUMENT`.
- A nil part on the way (`theme.colors.bg` when there is no `theme`) gives
  `LUAKIT_ERR_MISSING`.
- A part on the way that isn't a table (`terminal.name` when `terminal` is a string)
  gives `LUAKIT_ERR_TYPE`, and the message names that part:
  `config 'terminal.name': 'terminal' is a string value, expected a table`.
- Lookups are raw. Metatables inside the configuration are ignored, so reading a value
  never runs Lua code. A table that inherits keys through `__index` shows only its own
  keys.

Lists, integer keys, keys containing dots, and tables whose keys the application doesn't
know in advance are read with Lua's C API, through:

```c
luakit_status_t luakit_config_push_table(luakit_t *kit, const char *path);
```

On `LUAKIT_OK` it pushes the table at `path` (or the whole configuration when `path` is
NULL) onto the stack of `luakit_state(kit)`. The caller pops it. On any other status it
pushes nothing.

```c
if (luakit_config_push_table(kit, "keys") == LUAKIT_OK) {
  lua_State *L = luakit_state(kit);
  lua_pushnil(L);
  while (lua_next(L, -2)) {
    bind_key(lua_tostring(L, -2), lua_tostring(L, -1)); /* check types first */
    lua_pop(L, 1);
  }
  lua_pop(L, 1);
}
```

## Defaults

LuaKit has no defaults of its own. Each one is the `fallback` the application passes when
it reads the value, so it lives next to the code that uses it. A default never replaces a
value the user set: it's returned only when the lookup did not succeed.

Since LuaKit stores no defaults, a reload needs no special handling: if a key disappears
from the file, the next read returns the default again.

## Reloading

Reloading means calling `luakit_config_load` again.

- A successful load replaces the whole configuration with the new table. Nothing is
  merged, and keys missing from the new file are missing afterwards.
- A failed load (a missing file, a syntax or runtime error, a `config` that isn't a
  table, running out of memory) leaves the previous configuration exactly as it was.
  Values the failed file set before it stopped are discarded, so a half-run file is
  never applied. Only what the file did outside `config` on purpose stays done, such as
  calling application functions or writing to `_G`.
- Values the application already copied into C don't change. It reads them again after a
  successful reload, usually by keeping all reads in one function that it calls after
  every successful load.

There is no file watching. When to reload is the application's choice (a key binding, a
signal, inotify).

## String lifetime

`lookup_string` and `get_string` return a pointer into the Lua state, to the string that
is stored in the configuration. It is valid:

- until the next successful `luakit_config_load` or `luakit_config_load_string` on the
  kit (a failed one keeps it valid), or
- until `luakit_free(kit)`,

whichever comes first. `strdup` anything that must outlive a reload. The application
never frees these strings. When the fallback is returned, the result is the caller's own
`fallback` pointer.

## From Lua

Scripts and plugins can read the same configuration, but they can't change it. LuaKit
provides the function, and the application decides what it is called, by registering it
with the Bindings module:

```c
static const luaL_Reg k_app[] = {
    {"config", luakit_lua_config_get},
    {NULL, NULL},
};
luakit_register_namespace(kit, "app", k_app);
```

```lua
app.config("terminal")                   --> "alacritty", or nil when not set
app.config("appearance.font_size", 12)   --> 14, or 12 when not set or not an integer
app.config("appearance.colors")          --> a copy of the table

local size, err = app.config("appearance.font_size", 12)
if err then print(err) end               --> config 'appearance.font_size' is a string, expected an integer
```

- Paths work exactly as in C. A malformed path, or a path that isn't a string, raises a
  Lua error (`bad argument #1 to 'config' (malformed config path)`).
- A missing value (or no configuration loaded yet) returns `nil`, or the default when one
  is given, as a single result.
- A default sets the wanted type, with the C rules: a string default wants a string, a
  boolean default a boolean (`false` is a real value), an integer default an integer
  (`14.0` is accepted and returned as `14`), a float default any number (returned as a
  float), and a table default a table.
- When the value is there but doesn't fit the default, or a part of the path isn't a
  table, the result is the default (or `nil`) plus a second result holding the message.
  Without a default, any type is accepted and returned as it is.
- Tables come back as deep copies, fresh on every call (shared and cyclic tables keep
  their shape in the copy). A plugin can change its copy freely, and the configuration
  that C and other scripts read stays the same. A function stored in the configuration is
  returned as it is, since it can't be copied.
- These lookups never touch `luakit_error()` or `luakit_status()` and never call
  `on_error`, because they run in the middle of some other call (a run, an event
  callback). Check the second result instead.
- After a reload, the next call sees the new configuration. Copies taken earlier keep the
  old values.

## Writing Lua source

```c
luakit_status_t luakit_serialize(luakit_t *kit, int index);
int luakit_lua_serialize(lua_State *L);
```

`luakit_serialize` turns the value at `index` (on `luakit_state(kit)`) into Lua source
text and pushes it as a string. Loading the text with `return ` in front gives an equal
value back, so an application can save settings the user changed in a dialog, or a
session, as a file its configuration loader reads:

```c
lua_State *L = luakit_state(kit);
build_settings_table(L);                         /* the application's own code */
if (luakit_serialize(kit, -1) == LUAKIT_OK) {
  fprintf(f, "config = %s\n", lua_tostring(L, -1));
  lua_pop(L, 1);
}
lua_pop(L, 1);
```

```lua
{
  "first list entry",
  homepage = "https://example.org",
  tabs = {
    restore = true,
    width = 180,
  },
  ["user-agent"] = "spider",
}
```

- Tables are indented by two spaces, one entry per line, each followed by a comma. The
  list part comes first, in order, then the other keys, sorted (numbers, then booleans,
  then strings), so the same table always gives the same text and files diff well.
- Keys that are identifiers are written bare; others, including keywords like `end`,
  in brackets.
- Strings are quoted with `"`. Control characters become escapes (`\n`, `\t`, `\0`), and
  UTF-8 text is kept as it is.
- Integers are written as they are, floats in their shortest form that reads back
  exactly, always with a `.` or an exponent (`2.0`, `0.1`, `1e+300`), whatever the
  locale. Infinity and NaN become `1/0`, `-1/0` and `0/0`.
- Functions, userdata, threads, keys of those types, a table that contains itself
  (directly or further down), and nesting deeper than 200 are refused with
  `LUAKIT_ERR_TYPE`, naming where: `cannot serialize a function value at 'tabs.on_open'`.
  Nothing is pushed then. A table that appears twice without a cycle is written twice.
- Metatables are ignored; the raw contents are written.

`luakit_lua_serialize` is the same as a Lua function, registered under a name the
application chooses. It returns the text, or `nil, message`, and never touches
`luakit_error()`.

## Not covered yet

- Strings are not copied, so the application must re-read or copy them after a reload.
- Each kit has one configuration, always taken from the global `config`. A configurable
  table name, or several named configurations per kit, would be small additions.
- Paths have no integer keys (`colors.1`). In C, lists go through
  `luakit_config_push_table`; in Lua, through the copy of the table.
- Validation (ranges, allowed values such as `placement = "smart"`, lists of strings) is
  left to the application on purpose. It reads the value, checks it, and falls back to
  its default.
- Configuration values can't be changed in place, from C or from Lua. An application
  that saves settings writes a whole file with `luakit_serialize`.
