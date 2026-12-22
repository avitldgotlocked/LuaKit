# Theme

`#include <luakit/theme.h>` (or `<luakit/luakit.h>`).

A theme is a Lua file that returns a table. LuaKit loads it, keeps it as the kit's
active theme, and lets the application read properties by dotted path. LuaKit has
no list of property names and draws nothing: the application decides which properties
exist, which ones it needs, and how to apply them.

## Theme files

```lua
-- themes/dark.lua
local surface = "#313244"         -- locals and helpers are fine

return {
  name = "Dark",                  -- optional metadata
  author = "Example",

  colors = {
    background = "#1e1e2e",
    foreground = "#cdd6f4",
    accent = "#a6e3a1",
    border = surface,
    titlebar = { active = surface, inactive = "#181825" },
  },
  fonts = { main = "Inter", monospace = "JetBrains Mono" },
  sizes = { font = 14, titlebar = 28, border = 2, padding = 8 },
  rounded_corners = true,
}
```

- Any keys and any nesting are allowed. `name` and `author` are ordinary properties.
  The only thing LuaKit uses `name` for is the change event.
- The file runs in its own environment. It can read the globals (`string`, functions
  the application registered), but assigning a global stays inside the theme file, so
  loading a theme never changes `_G`. Only the returned table is kept.
- The theme is stored in the Lua registry, apart from the configuration (`config.md`).
  The two never see each other's values.

## Base theme and inheritance

An optional base theme sits under the active theme. Lookups read the effective theme,
which is the base with the active theme merged over it. A user theme then only needs
the properties it changes:

```c
luakit_status_t luakit_theme_load_base(luakit_t *kit, const char *path);
luakit_status_t luakit_theme_load_base_string(luakit_t *kit, const char *code,
                                              const char *chunk);
luakit_status_t luakit_theme_clear_base(luakit_t *kit);
```

```lua
-- base.lua (the application's default)           -- custom.lua (the user's)
return {                                           return {
  colors = {                                         colors = { accent = "#89b4fa" },
    background = "#1e1e2e",                        }
    foreground = "#cdd6f4",
    accent = "#a6e3a1",
  },
  sizes = { font = 14, padding = 8 },
}
-- effective: colors = { background = "#1e1e2e", foreground = "#cdd6f4",
--                       accent = "#89b4fa" }, sizes = { font = 14, padding = 8 }
```

The merge rules, for each key:

| Active theme's value | Base theme's value | Effective |
|---|---|---|
| absent | anything | the base's |
| a table (not a list) | a table | the two merged, recursively, by these same rules |
| a list (a table with `[1]` set) | anything | the active list, whole (lists are values: a 1-entry palette doesn't keep the base's 2nd and 3rd entries) |
| a table | not a table | the active table |
| a string, number or boolean (including `false`) | anything, including a table | the active value |

- The merge makes new tables. Neither the base nor the active theme is changed, and
  either can be replaced later.
- A theme can't remove a base property, since `nil` means absent. It can set it to `false`
  or `"none"` if the application treats that as "off".
- Either layer may be missing. With only a base, the base is the effective theme; with
  only an active theme, it is used as it is (a standalone theme).
- Loading or clearing either layer re-merges and sends `theme_changed`. A failed load of
  either layer changes nothing. The merge itself is protected too: a cycle shared by both
  themes, or running out of memory, fails the load and keeps the previous state.
- `luakit_theme_clear` removes the active theme, and the base shows through.
  `luakit_theme_clear_base` removes the base. `luakit_theme_loaded` is 1 while either
  exists.

## Theme chains

A theme file can name the theme it builds on, with a string `base`:

```lua
-- themes/mocha-blue.lua
return {
  base = "mocha",
  colors = { accent = "#89b4fa" },
}
```

LuaKit doesn't know where themes live, so it asks the application, through a resolver
that maps a name to a file:

```c
typedef int (*luakit_theme_resolve_fn)(luakit_t *kit, const char *name, char *path,
                                       size_t size, void *data);
void luakit_theme_set_resolver(luakit_t *kit, luakit_theme_resolve_fn fn, void *data);
```

```c
static int find_theme(luakit_t *kit, const char *name, char *path, size_t size, void *data) {
  (void)kit;
  const app_t *app = data;
  snprintf(path, size, "%s/themes/%s.lua", app->config_dir, name);
  if (access(path, R_OK) == 0) {
    return 1;
  }
  snprintf(path, size, "%s/themes/%s.lua", app->data_dir, name);
  return access(path, R_OK) == 0;
}

luakit_theme_set_resolver(kit, find_theme, app);
```

The resolver writes a NUL-terminated path of at most `size` bytes and returns nonzero,
or returns 0 when there is no such theme. With a resolver set, every theme load (active
or base layer, file or string) follows the chain: it loads the named base, then that
file's `base`, and so on, and merges them from the deepest up by the rules above. The
result is that layer's theme, so a chain under the active theme still has the base
layer under it.

| Status | When |
|---|---|
| `LUAKIT_ERR_NOT_FOUND` | the resolver returned 0: `theme base 'mocha' not found` |
| `LUAKIT_ERR_TYPE` | `base` isn't a string |
| `LUAKIT_ERR_RUNTIME` | a name comes back around (`theme base chain has a cycle: a -> b -> a`), or the chain is longer than 32 |
| any load status | a file in the chain is missing, doesn't compile, fails, or doesn't return a table |

A failed chain fails the whole load and changes nothing, as for any failed load.
Without a resolver, `base` is an ordinary property and nothing is followed, as before.
`base` stays in the merged theme in both cases.

## Loading and switching

```c
luakit_status_t luakit_theme_load(luakit_t *kit, const char *path);
luakit_status_t luakit_theme_load_string(luakit_t *kit, const char *code, const char *chunk);
luakit_status_t luakit_theme_clear(luakit_t *kit);
int luakit_theme_loaded(const luakit_t *kit);
```

| Status | When |
|---|---|
| `LUAKIT_OK` | The file ran and returned a table. It is now the active theme. |
| `LUAKIT_ERR_FILE` | The file is missing or can't be read. |
| `LUAKIT_ERR_SYNTAX` | The file doesn't compile. |
| `LUAKIT_ERR_RUNTIME` | The file raised an error. |
| `LUAKIT_ERR_TYPE` | It returned something other than a table: `dark.lua: returned a string value, expected a table` |
| `LUAKIT_ERR_ARGUMENT` | `kit`, `path` or `code` is NULL. |
| `LUAKIT_ERR_MEMORY` | Out of memory. |

- A successful load replaces that layer whole. Nothing of the previous active theme is
  merged in: a property the new theme doesn't have comes from the base theme if there is
  one, and is missing otherwise, so the application's default applies.
- A failed load changes nothing. The previous theme stays active, strings already read
  from it stay valid, and no event is sent. Values a half-run theme file built are
  discarded.
- `luakit_theme_load_string` takes source text, for example a default theme built into
  the program. `chunk` names it in messages; NULL means `"=theme"`.
- `luakit_theme_clear` unloads the active theme, leaving only the base theme's
  properties (none, without a base). Clearing when nothing is loaded does nothing.
- `luakit_theme_loaded` returns 1 while an active or a base theme is loaded. To read the
  metadata, use `luakit_theme_get_string(kit, "name", NULL)`.

A typical start-up, falling back to a built-in theme:

```c
if (luakit_theme_load(kit, user_theme) != LUAKIT_OK) {
  luakit_theme_load_string(kit, k_default_theme, "=default-theme");
}
```

### Change notification

After every successful load, and after clearing a loaded theme, LuaKit emits the event
`LUAKIT_THEME_EVENT` (`"theme_changed"`) through the Events module (`events.md`). It has
one argument: the new theme's `name`, or `nil` when it has none (or it isn't a string),
and `nil` after a clear.

```lua
app.on("theme_changed", function(name)
  print("theme is now", name)
  redraw_widgets()                    -- whatever the application offers
end)
```

- If nobody subscribed, or the application never gave Lua `on`, the event costs nothing.
- The callbacks run after the switch is complete, so they already see the new theme.
- A callback that loads another theme starts a nested switch. Both events arrive, in
  order, and the inner theme is the one left active.
- If a `theme_changed` callback fails, the switch isn't undone.
  `luakit_theme_load` still returns `LUAKIT_OK`. The failure is reported like any event
  callback's: through `on_error`, and in `luakit_error()` / `luakit_status()` afterwards.
- LuaKit never redraws anything. A C application that changes the theme itself can go by
  the return value.

## Reading properties

The API and rules are the same as the configuration's (see `config.md`), with `theme`
in the messages:

```c
luakit_status_t luakit_theme_lookup_string(luakit_t *kit, const char *path, const char **out);
luakit_status_t luakit_theme_lookup_integer(luakit_t *kit, const char *path, long long *out);
luakit_status_t luakit_theme_lookup_number(luakit_t *kit, const char *path, double *out);
luakit_status_t luakit_theme_lookup_boolean(luakit_t *kit, const char *path, int *out);

const char *luakit_theme_get_string(luakit_t *kit, const char *path, const char *fallback);
long long luakit_theme_get_integer(luakit_t *kit, const char *path, long long fallback);
double luakit_theme_get_number(luakit_t *kit, const char *path, double fallback);
int luakit_theme_get_boolean(luakit_t *kit, const char *path, int fallback);

luakit_status_t luakit_theme_push_table(luakit_t *kit, const char *path);  /* NULL: all */
```

```c
const char *bg = luakit_theme_get_string(kit, "colors.background", "#000000");
long long bar = luakit_theme_get_integer(kit, "sizes.titlebar", 24);
```

Lookups follow these rules:

- A path is keys joined by dots. A malformed path (`""`, `a..b`) is
  `LUAKIT_ERR_ARGUMENT`.
- An absent property, an absent table on the way, or no theme at all gives
  `LUAKIT_ERR_MISSING`. That doesn't count as a failure: there's no message and no
  `on_error`, and `get_*` returns the fallback.
- A wrong type gives `LUAKIT_ERR_TYPE` and is reported, for example
  `theme 'sizes.padding' is a number that is not an integer, expected an integer`, or
  `theme 'name.first': 'name' is a string value, expected a table`. `get_*` returns the
  fallback.
- Nothing is converted, except that `14.0` is accepted as an integer and any number as a
  float. `"14"` is not a number, `2` is not a boolean, and `14` is not a string.
- Lists and tables with keys the application doesn't know in advance are read with
  `luakit_theme_push_table` and Lua's C API (see `config.md`).

### Colors

```c
typedef struct { unsigned char r, g, b, a; } luakit_color_t;   /* 0-255 each */

luakit_status_t luakit_color_parse(const char *text, luakit_color_t *out);
luakit_status_t luakit_theme_lookup_color(luakit_t *kit, const char *path, luakit_color_t *out);
luakit_color_t luakit_theme_get_color(luakit_t *kit, const char *path, luakit_color_t fallback);
```

| Text | Meaning |
|---|---|
| `#RGB` | each digit doubled: `#f80` is `#ff8800`; alpha 255 |
| `#RGBA` | the same, with alpha: `#f808` is alpha `0x88` |
| `#RRGGBB` | alpha 255 (opaque) |
| `#RRGGBBAA` | alpha as given |

- Hex digits may be upper or lower case.
- Anything else is rejected with `LUAKIT_ERR_ARGUMENT`: no `#`, another length, a space,
  a non-hex character, a color name. `out` is then left unchanged.
- `luakit_color_parse` needs no kit and doesn't allocate. It stops reading at the first
  character too many, so overlong input can't overflow anything.
- `luakit_theme_lookup_color` reads a theme property and parses it. A property that isn't
  a string, or isn't a color, is `LUAKIT_ERR_TYPE` and is reported:
  `theme 'colors.bad' is not a color: '#12' (expected #RGB, #RGBA, #RRGGBB or #RRGGBBAA)`.
- To get floats for a graphics API, divide by 255.0f. LuaKit depends on no graphics
  library.

### Defaults and validation

LuaKit has no theme schema and no default theme. Defaults are the application's
fallback arguments, written next to the code that uses them. Validation is the
application's code: it reads a value, checks it (a valid color, a sensible size), and
uses its default otherwise. A window manager's themes and a terminal's can therefore
have nothing in common.

If the application wants a full default theme, it can ship one as a file or string and
load it when the user's theme fails, as shown above. Its own fallbacks still cover
properties a user theme leaves out.

## From Lua

`luakit_lua_theme_get` is a Lua function the application registers under a name of its
choice. It behaves exactly like `luakit_lua_config_get` (`config.md`):

```c
static const luaL_Reg k_app[] = {{"theme", luakit_lua_theme_get}, {NULL, NULL}};
```

```lua
app.theme("colors.accent")             --> "#a6e3a1", or nil
app.theme("sizes.font", 12)            --> 14, or 12 when missing or not an integer
local colors = app.theme("colors")     --> a copy: changing it changes nothing
```

It's read-only: tables come back as deep copies, and it never touches `luakit_error()` or
`on_error`. A wrong type returns `default, message`.

## String lifetime

Strings returned by `lookup_string` and `get_string` point into the Lua state, at
strings stored in the theme. They stay valid until the next successful load or clear of
either theme, or `luakit_free()`. A failed load keeps them valid. Copy anything that
has to outlive a switch. Never free them.

Values copied into C variables don't change by themselves when the theme changes.
Re-read them on `theme_changed`, or after `luakit_theme_load` returns `LUAKIT_OK`.

## Not covered yet

- There are no theme collections. An application that offers several themes keeps
  their paths itself (its resolver usually knows them anyway), as lwm does with its
  themes menu.
- Color names and other color syntaxes (`rgb(...)`, `hsl(...)`) aren't parsed. An
  integer color (`0xff8000`, which lwterm accepts) is read with
  `luakit_theme_lookup_integer`.
- Nothing watches theme files. The application decides when to reload.
