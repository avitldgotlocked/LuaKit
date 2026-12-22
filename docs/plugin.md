# Plugins

`#include <luakit/plugin.h>` (or `<luakit/luakit.h>`).

LuaKit discovers Lua plugins in directories the application names. It loads them (their
requirements first), tracks their state, and unloads them again, removing the event
callbacks each one subscribed. What a plugin can actually do is the API the application
registered with the other modules: functions through Bindings, events through Events,
settings through Configuration and Theme. LuaKit knows nothing about browsers, window
managers or mail.

## Trust

Plugins are trusted code. They run in the application's Lua state, with every library
and function it offers. The per-plugin environment keeps their globals apart, but it
doesn't stop a plugin from writing to `_G` on purpose, calling `os.execute` (if the
application opened `os`), or calling anything the application registered. Opening fewer
standard libraries (`luakit_options_t.libs`) reduces what plugins can reach without
making a sandbox. Only install plugins you would run as a script yourself.

What LuaKit does guarantee:

- Plugin errors are caught (protected calls) and reported. They never crash the host.
- Each plugin's records, environment and callbacks belong to one kit. One kit's plugins
  can't affect another kit's.
- Unloading a plugin removes only its own callbacks, never the application's or another
  plugin's.

## Directory format

```
plugins/                      a directory the application scans
  greeter/
    plugin.lua                metadata (required)
    main.lua                  entry point (default name)
  history/
    plugin.lua
    lib/history.lua           entry = "lib/history.lua"
  notes.txt                   not a directory with plugin.lua: ignored
```

`plugin.lua` returns a table:

```lua
return {
  id = "history",                     -- required, unique
  name = "History",                   -- required
  version = "1.0.0",                  -- optional
  description = "Remembers visited hosts",
  author = "Someone",
  entry = "lib/history.lua",          -- optional, default "main.lua"
  requires = {                        -- optional: plugins to load first
    "util",                           --   any version
    greeter = ">=1.2",                --   with a version constraint
  },
  luakit = ">=1.0",                   -- optional: LuaKit versions it works with
  app = "^2",                         -- optional: application API versions
}
```

| Field | Rule | Invalid gives |
|---|---|---|
| `id` | required string; parts of letters, digits, `_`, `-` joined by `.` | `LUAKIT_ERR_TYPE` / `LUAKIT_ERR_PLUGIN` |
| `name` | required string | `LUAKIT_ERR_TYPE` |
| `version` | optional; a version, `MAJOR[.MINOR[.PATCH]][-pre][+build]` | `LUAKIT_ERR_TYPE` / `LUAKIT_ERR_PLUGIN` |
| `description`, `author` | optional strings | `LUAKIT_ERR_TYPE` |
| `entry` | optional string: a path inside the plugin's directory (no leading `/`, no `..` parts) | `LUAKIT_ERR_TYPE` / `LUAKIT_ERR_PLUGIN` |
| `requires` | optional table: list entries are plugin ids (any version), `id = "constraint"` entries add a version constraint. List entries load in their order, then keyed ones sorted by id. | `LUAKIT_ERR_TYPE` / `LUAKIT_ERR_PLUGIN` |
| `luakit` | optional version constraint on LuaKit | `LUAKIT_ERR_TYPE` / `LUAKIT_ERR_PLUGIN` |
| `app` | optional version constraint on the application's API | `LUAKIT_ERR_TYPE` / `LUAKIT_ERR_PLUGIN` |

Other fields are ignored, so applications and plugins can add their own (for example
`homepage`). The metadata file runs like a theme file: in a fresh environment, without
changing globals. It should only return data.

### Plugins without metadata

spider and silk plugins are a single `NAME.lua` file, or a `NAME/init.lua` directory, with
no metadata. LuaKit discovers both forms as well, so such plugins keep working unchanged:

```
plugins/
  clock.lua           id "clock", entry clock.lua, dir plugins/
  weather/
    init.lua          id "weather", entry init.lua, dir plugins/weather
```

- The id (and the name) is the file or directory name. It must be a valid id, or the
  plugin is reported and left out.
- They have no version, requirements or constraints. Everything else is the same: their
  own environment, `plugin.init`/`plugin.shutdown`, ownership, unloading and refresh.
- A directory with `plugin.lua` is always a plugin with metadata, even if it also has an
  `init.lua`. Adding a `plugin.lua` is how such a plugin gains metadata later.

## Discovery

```c
luakit_status_t luakit_plugin_scan(luakit_t *kit, const char *dir);
size_t luakit_plugin_count(luakit_t *kit);
luakit_status_t luakit_plugin_at(luakit_t *kit, size_t index, luakit_plugin_info_t *out);
luakit_status_t luakit_plugin_find(luakit_t *kit, const char *id, luakit_plugin_info_t *out);
```

```c
luakit_plugin_scan(kit, user_dir);     /* ~/.config/app/plugins: wins on duplicate ids */
luakit_plugin_scan(kit, system_dir);   /* /usr/share/app/plugins */

for (size_t i = 0; i < luakit_plugin_count(kit); i++) {
  luakit_plugin_info_t p;
  luakit_plugin_at(kit, i, &p);
  printf("%s %s (%s)\n", p.id, p.version ? p.version : "", p.enabled ? "on" : "off");
}
```

- `scan` looks at each entry of `dir`, in alphabetical order of name: a subdirectory
  holding `plugin.lua`, or (without metadata) a subdirectory holding `init.lua`, or a
  `NAME.lua` file. It appends the valid ones to the kit's list. Other files and
  directories, and dot files, are ignored.
- Which directories are scanned, and in which order, is up to the application. Call
  `scan` once per directory, highest precedence first.
- When an id was already discovered, the first plugin keeps it, and the second is
  reported as `LUAKIT_ERR_EXISTS` (`.../plugin.lua: plugin id 'hello' is
  already used by /home/u/.config/app/plugins/hello`).
- Invalid plugins (bad metadata, a syntax error in `plugin.lua`) are reported one by one
  through `on_error` and left out. The rest of the directory is still scanned.
  `scan` returns the last failure's status, or `LUAKIT_OK`.
- A directory that doesn't exist holds no plugins, and `scan` returns `LUAKIT_OK`. One that can't be
  read (not a directory, no permission) gives `LUAKIT_ERR_FILE`.
- Scanning again skips plugin directories that are already known, so it only adds new
  plugins. Metadata of known plugins isn't re-read; `luakit_plugin_refresh` does that.
- Scanning never runs a plugin's entry file.

`luakit_plugin_info_t`:

| Field | |
|---|---|
| `id`, `name` | always set |
| `version`, `description`, `author` | NULL when absent |
| `dir` | the plugin's directory, as `dir/subdirectory` |
| `state` | `LUAKIT_PLUGIN_DISCOVERED`, `_LOADED` or `_FAILED` |
| `enabled` | 1 or 0 |
| `error` | when `FAILED`, why; else NULL |

The strings belong to the kit. `id`, `name`, `version`, `description`, `author` and `dir`
stay valid until `luakit_free()`, because records are never freed, even when a refresh
drops or replaces a plugin. `error` stays valid until that plugin is next loaded or
unloaded. The struct is a snapshot, so get a fresh one to see state changes.

## Versions

Four version numbers are involved, and they are kept apart:

| | Declared by | Checked against |
|---|---|---|
| the plugin's own `version` | the plugin | constraints of plugins that require it |
| `luakit` | the plugin | `luakit_version()` (`LUAKIT_VERSION_STRING`, 1.0.1) |
| `app` | the plugin | the version the application declares with `luakit_plugin_set_app_version` |
| `requires = { id = "..." }` | the plugin | the required plugin's `version` |

```c
luakit_status_t luakit_plugin_set_app_version(luakit_t *kit, const char *version); /* NULL: none */
luakit_status_t luakit_version_satisfies(const char *version, const char *constraint, int *ok);
```

A constraint is one or more comparisons separated by spaces or commas, all of which must
hold:

| Comparison | Meaning |
|---|---|
| `1.2.3`, `=1.2.3`, `==1.2` | equal (missing parts are 0) |
| `!=1.2` | not equal |
| `>1.2`, `>=1.2`, `<2`, `<=2.0.1` | ordered comparisons; `>= 1.2` with a space works too |
| `^1.2.3` | at least 1.2.3, below 2.0.0 (for 0.x: below the next minor version) |
| `~1.2.3` | at least 1.2.3, below 1.3.0 |
| `*` | any version |

So `">=1.0, <2"` and `"^1.0"` mean the same.

Versions compare part by part, numerically. A pre-release (`1.0.0-beta`) is below
its release, and pre-releases compare as text. Build metadata (`+build.7`) is ignored.

What gets checked, and when:

- The scan checks the syntax of `version`, `luakit`, `app` and every constraint in
  `requires`. Errors are reported, and the plugin is left out.
- Loading checks the rest, in the plan, before anything runs:
  - `luakit` must hold for this LuaKit (`plugin 'x' requires LuaKit >=2.0, this is 1.0.1`).
  - `app` must hold for the declared application version. A plugin with an `app`
    constraint is refused while the application has declared none, because nothing could
    vouch for it (`... requires application API >=3.1, this is undeclared`).
  - Each required plugin must have a `version` that satisfies its constraint
    (`plugin 'x' requires 'lib' >=2.0, which is version 1.4.0`). A required plugin
    without a version fails any constraint other than `*`.
  - All of these are `LUAKIT_ERR_PLUGIN`, and the plugin is marked `FAILED` with the
    reason.

LuaKit only checks versions. It never looks for another version of a plugin: each id is
discovered once, from the directory with the highest precedence.

`luakit_version_satisfies` is the same check, for the application's own use. It returns
`LUAKIT_ERR_ARGUMENT` for a malformed version or constraint.

## Enabled, discovered, loaded

```c
luakit_status_t luakit_plugin_set_enabled(luakit_t *kit, const char *id, int enabled);
```

Every plugin has two independent properties: enabled (a flag the application controls,
on by default) and state (discovered, loaded, or failed).

- A disabled plugin is never loaded, whether asked for directly
  (`LUAKIT_ERR_PLUGIN: plugin 'noisy' is disabled`), by `load_enabled`, or as a
  requirement of another plugin.
- Disabling a loaded plugin doesn't unload it, so there's no surprise teardown from a
  settings change. Call `luakit_plugin_unload` for that. The flag only governs future
  loads.

### Saving and restoring enabled flags

LuaKit keeps no file of its own. The application stores the flags wherever it stores
its settings, often in its configuration, which the Configuration module already reads:

```lua
-- config.lua
return { plugins = { disabled = { "noisy", "trim" } } }
```

```c
luakit_plugin_scan(kit, dir);                                  /* 1. discover */
if (luakit_config_push_table(kit, "plugins.disabled") == LUAKIT_OK) { /* 2. restore */
  lua_State *L = luakit_state(kit);
  for (lua_Integer i = 1; i <= (lua_Integer)lua_rawlen(L, -1); i++) {
    if (lua_rawgeti(L, -1, i) == LUA_TSTRING) {
      luakit_plugin_set_enabled(kit, lua_tostring(L, -1), 0);  /* unknown ids: NOT_FOUND */
    }
    lua_pop(L, 1);
  }
  lua_pop(L, 1);
}
luakit_plugin_load_enabled(kit);                               /* 3. load the rest */
```

To save, walk `luakit_plugin_count` / `luakit_plugin_at` and write out the ids whose
`info.enabled` is 0. A refresh keeps the flags. New plugins start enabled; an
application that wants new plugins off until the user approves them disables them right
after the scan.

### From Lua

If the application wants scripts (a settings plugin, say) to see and toggle plugins, it
registers these functions under names of its choice. Nothing is exposed until the
application registers them, so it decides which scripts can do this:

```c
static const luaL_Reg k_plugins[] = {
    {"list", luakit_lua_plugin_list},
    {"enable", luakit_lua_plugin_enable},
    {"disable", luakit_lua_plugin_disable},
    {NULL, NULL},
};
luakit_register_namespace(kit, "app.plugins", k_plugins);
```

```lua
for _, p in ipairs(app.plugins.list()) do
  print(p.id, p.name, p.version, p.enabled, p.loaded, p.state, p.error, p.changed)
end
app.plugins.disable("noisy")     -- an unknown id raises "no plugin 'noisy'"
```

- `list()` returns fresh tables (with `id`, `name`, `version`, `description`, `author`,
  `dir`, `enabled`, `loaded`, `state` as `"discovered"`/`"loaded"`/`"failed"`, `error`,
  `changed`), so changing them changes nothing.
- `enable` and `disable` only set the flag, as `luakit_plugin_set_enabled` does. A
  plugin may disable itself or another plugin. Nothing is loaded or unloaded by it:
  loading and unloading stay with the application, which can offer its own Lua function
  for them, with its own policy.

## Refreshing

```c
luakit_status_t luakit_plugin_refresh(luakit_t *kit);
```

Scans again every directory ever given to `luakit_plugin_scan`, in the same order, and
rebuilds the plugin list from what is on disk now:

| On disk | Plugin not loaded | Plugin loaded |
|---|---|---|
| new plugin directory | added (enabled) | (cannot be loaded yet) |
| unchanged | kept as is: state, error and enabled flag | kept |
| `plugin.lua` changed | re-read; the enabled flag is kept, the state is reset to discovered | kept running under its old metadata; `info.changed = 1` |
| entry file changed (modification time or size) | nothing to do: it is read at load | kept; `info.changed = 1` |
| directory removed | dropped from the list | kept, still listed; `info.changed = 1` |
| `plugin.lua` now invalid | reported, dropped | kept; `info.changed = 1` |
| another directory claims a loaded plugin's id | | the loaded plugin keeps it; the newcomer is reported as a duplicate |

- Refresh runs `plugin.lua` files (they are the metadata) but never an entry file.
- A loaded plugin is never reloaded behind the application's back. To pick up a change:
  `luakit_plugin_unload`, `luakit_plugin_refresh`, `luakit_plugin_load`. Unloading alone
  keeps the old metadata until the next refresh.
- `info.changed` (and `changed` in `list()`) is how the application finds out, for
  example to offer "plugin X was updated, reload it?".
- Info strings of dropped or replaced plugins stay valid until `luakit_free`.
  Unchanged plugins keep their records, so refreshing often doesn't grow memory.
- If the refresh itself runs out of memory, the list stays exactly as it was. Problems
  with single plugins are reported (`on_error`), and refresh returns the last one's
  status, like scan.
- Only the entry file is watched for changes. Other files a plugin loads itself aren't.

## Discovered, enabled, loaded: summary

| | Meaning | Changed by |
|---|---|---|
| discovered | in the list (found by scan or refresh) | `scan`, `refresh` |
| enabled | allowed to load | `set_enabled`, Lua `enable`/`disable` |
| loaded | its code is running | `load`, `load_enabled`, `unload`, `unload_all` |

## Loading

```c
luakit_status_t luakit_plugin_load(luakit_t *kit, const char *id);
luakit_status_t luakit_plugin_load_enabled(luakit_t *kit);
```

Loading a plugin happens in these steps:

1. LuaKit resolves the requirements depth-first, in the order `requires` lists them,
   without running anything. It refuses:
   - an unknown requirement: `LUAKIT_ERR_NOT_FOUND`, `plugin 'x' requires 'y', which was not found`
   - a disabled one: `LUAKIT_ERR_PLUGIN`
   - a cycle: `LUAKIT_ERR_PLUGIN`, `circular requirement: a -> b -> a`
2. Each required plugin that isn't loaded yet is loaded with these same steps. If one fails, the plugin isn't loaded (`LUAKIT_ERR_PLUGIN: plugin
   'x' not loaded: required plugin 'y' failed`). Requirements that already loaded stay
   loaded.
3. The entry file runs in a new environment of its own. Reading a global falls
   through to `_G` (the application's API, the standard libraries, what other plugins put
   in `_G` on purpose). Assigning a global stays in the plugin. `plugin` is a table with
   `id`, `name`, `version` and `dir`; the plugin adds its lifecycle functions to it.
   `require` is the plugin's own (see [Modules](#modules-inside-a-plugin)).
4. `plugin.init()` runs, with no arguments, if the entry file defined it.
5. The plugin is `LOADED`. Loading a loaded plugin does nothing.

```lua
-- greeter/main.lua
local count = 0

browser.on("page_loaded", function(url)       -- the application's API
  count = count + 1
  browser.notify(plugin.name .. ": hello, " .. url)
end)

function plugin.init()
  browser.notify(plugin.name .. " " .. plugin.version .. " ready")
end

function plugin.shutdown()
  browser.notify("goodbye after " .. count .. " pages")
end
```

If anything fails, whether a missing entry file (`LUAKIT_ERR_FILE`), a syntax error, a
runtime error in the entry file, or an error in `init` (`plugin 'x' init: ...`), the
plugin becomes `FAILED`:

- Every event callback it had subscribed so far is removed.
- Its environment is dropped.
- `info.error` keeps the message.
- The failure is reported through `on_error`.

What the plugin did through the application's own API before failing (opened a panel,
added a key binding) can't be undone by LuaKit. A failed plugin can be loaded again.

`luakit_plugin_load_enabled` loads every enabled plugin that isn't loaded, in discovery
order, each with its requirements first. A failure doesn't stop the others. Each one is
reported once, so a plugin whose requirement failed earlier in the same call is refused
without trying that requirement again. It returns the last failure's status.

## Modules inside a plugin

A plugin can split its code into files and `require` them by their path relative to the
plugin's directory, with dots for slashes, as with Lua's own `require`:

```
tabs-plus/
  plugin.lua
  main.lua            local ui = require("lib.ui")
  lib/ui.lua
  lib/store/init.lua  require("lib.store")
```

- `require(name)` looks for `<dir>/<name>.lua`, then `<dir>/<name>/init.lua`.
- A module found there runs in the plugin's environment, so it sees `plugin`, shares the
  plugin's globals, and its event callbacks belong to the plugin. It gets the module name
  and the file path as `...`, like with Lua's `require`.
- The result is cached per plugin: the second `require` of the same name returns the
  same value without running the file again. A module that returns nothing gives
  `true`. Unloading the plugin drops the cache, so a reload reads the files again.
- A name not found in the plugin's directory goes to the global `require` (standard
  libraries, `package.path`, modules the application installed). Two plugins with a
  `lib/util.lua` each get their own.
- Errors read like Lua's: `error loading module 'lib.ui' from file '.../lib/ui.lua'`.
  A runtime error in a module is raised in the `require` call.

## Unloading

```c
luakit_status_t luakit_plugin_unload(luakit_t *kit, const char *id);
luakit_status_t luakit_plugin_unload_all(luakit_t *kit);
```

1. If a loaded plugin `requires` this one, the unload is refused with
   `LUAKIT_ERR_PLUGIN` ("plugin 'util' is required by 'uses-util'; unload that first").
   `unload_all` goes in reverse load order, so it never hits this.
2. `plugin.shutdown()` runs if the plugin defined it, still as that plugin
   (`luakit_plugin_current` is its id). If it fails, the failure is reported
   (`plugin 'x' shutdown: ...`, `on_error`, `luakit_error()`), and the unload still
   completes and returns `LUAKIT_OK`.
3. The application's unload handler runs, if it set one (see below), so it can release
   its own resources that belong to the plugin.
4. Every event callback the plugin owns is removed (see below), and its environment is
   dropped.
5. The state is back to `DISCOVERED`, and the plugin can be loaded again later.

Steps 3 and 4 also run when a load fails after the entry file started, so a plugin that
created timers and then failed leaves nothing behind either.

- Unloading a plugin that isn't loaded does nothing.
- Unloading or loading a plugin while it is being loaded or unloaded (from its own code)
  does nothing.
- Function references the plugin made, and tasks it started, are dropped with its event
  callbacks (see callbacks.md). The application calling one afterwards gets
  `LUAKIT_ERR_STALE` instead of running the old plugin's code.
- `luakit_depth` (core.md) tells an application function whether it was called from
  deep inside Lua, if it prefers to defer a reload until the outermost call returns.
- A plugin may unload itself from one of its callbacks, through an application function
  that calls `luakit_plugin_unload`. The rest of that callback still runs, but as
  nobody's code: `luakit_plugin_current` returns NULL, and the Events `on` function
  refuses to subscribe it.
- `luakit_free` releases everything but calls neither `shutdown` functions nor the
  unload handler. Call `luakit_plugin_unload_all` first if they should run.

## Application resources: current plugin and the unload handler

LuaKit removes a plugin's event callbacks by itself. Whatever the plugin created through
the application's own API (timers, key bindings, menu entries, hooks) is the
application's to clean up, so the application needs to know who created it and when
that plugin goes.

```c
const char *luakit_plugin_current(lua_State *L);

typedef void (*luakit_plugin_fn)(luakit_t *kit, const char *id, void *data);
luakit_status_t luakit_plugin_set_unload_handler(luakit_t *kit, luakit_plugin_fn fn,
                                                 void *data);
```

```c
static int l_add_timer(lua_State *L) {             /* app.add_timer(seconds, fn) */
  const char *owner = luakit_plugin_current(L);    /* NULL: the user's own scripts */
  timer_t *t = timer_new(luaL_checknumber(L, 1), ref_function(L, 2));
  t->owner = owner ? strdup(owner) : NULL;
  return 0;
}

static void on_unload(luakit_t *kit, const char *id, void *data) {
  timers_remove_owned_by(data, id);                /* only this plugin's */
}

luakit_plugin_set_unload_handler(kit, on_unload, &app->timers);
```

`luakit_plugin_current(L)` is meant for the application's C functions called from Lua,
with the `lua_State` they received, which may be a coroutine.

- It returns the id of the plugin whose code is calling, decided the same way as for
  event callbacks (next section): the environment of the nearest Lua function, or else
  the plugin LuaKit is running code for (entry file, `init`, `shutdown`, its event
  callbacks).
- Nested calls are handled. If plugin A's callback calls into the application, which
  runs plugin B's code, B is current inside B's code and A again afterwards. The
  previous context is always restored, also after errors.
- It returns NULL for the application's own code, for code of a plugin that is no
  longer loaded, and for a NULL `L`.
- It is isolated per kit, because it reads `L`'s own registry.
- The returned string belongs to the kit and stays valid until `luakit_free`. Copy it if
  you keep it longer, which is usually the case for a resource that outlives the call.

The unload handler is called once per plugin that unloads, or whose load fails after its
entry file started. It runs after `plugin.shutdown` and before LuaKit drops the
plugin's event callbacks, with `id` valid during the call. It must not load or unload
plugins. Each plugin's resources are separate, so removing those of one id never
touches another plugin's.

## Which callbacks belong to a plugin

When Lua code calls the event `on` function, the new callback gets an owner:

1. If the nearest Lua function on the call stack that reads globals belongs to a loaded
   plugin, so its environment is that plugin's, the callback is that plugin's. This
   works whenever the plugin subscribes: while loading, from a timer the application
   runs later, or from inside a callback.
2. Otherwise, if LuaKit is running code for a plugin at that moment, the callback is
   that plugin's. That covers its entry file, `init`, `shutdown`, or one of its own event
   callbacks. So helper code living in the global environment, such as a module the
   plugin `require`d or a host Lua function it calls, still subscribes on the plugin's
   behalf.
3. Otherwise it belongs to the application and is never removed by plugin unloads.

Callbacks are removed on unload (or a failed load) only if their owner is that plugin.
The application's own callbacks, and other plugins', are untouched, and an unloaded
plugin's callbacks can't run any more. Handles a plugin kept for those callbacks become
stale (`off` returns `false`). The event list itself is described in `events.md`.

The one case LuaKit can't attribute is code in the global environment that subscribes
later, outside any of the above. An example is a `require`d module's function that the
application calls directly from C. Such callbacks count as the application's. Plugins
should subscribe from their own files, or remove those callbacks in `plugin.shutdown`.

## Errors

| Status | Typical cause |
|---|---|
| `LUAKIT_ERR_ARGUMENT` | NULL kit, dir, id or out |
| `LUAKIT_ERR_FILE` | unreadable plugin directory; missing entry file |
| `LUAKIT_ERR_SYNTAX`, `_RUNTIME` | errors in `plugin.lua`, the entry file, `init` or `shutdown` |
| `LUAKIT_ERR_TYPE` | metadata field of the wrong type; `plugin.lua` not returning a table |
| `LUAKIT_ERR_EXISTS` | duplicate plugin id |
| `LUAKIT_ERR_NOT_FOUND` | unknown plugin id; missing requirement |
| `LUAKIT_ERR_PLUGIN` | invalid id or entry path; disabled; circular requirement; failed requirement; unload refused |
| `LUAKIT_ERR_MEMORY` | out of memory |

Everything follows Core: the status is returned, `luakit_error()` has the message, and
`on_error` is called once per failure.

## Inspecting a plugin before adding it

```c
luakit_status_t luakit_plugin_inspect(luakit_t *kit, const char *path,
                                      luakit_plugin_info_t *out);
```

Reads a plugin at `path` (a directory with `plugin.lua` or `init.lua`, or a single
`.lua` file) and checks whether it would load here, without adding it to the list or
running its entry file. An "install plugin" dialog uses it to show what the user is
about to add.

`out` gets the same fields as `luakit_plugin_find`, with `state` `DISCOVERED`, plus the
text fields every info has:

| Field | Content |
|---|---|
| `requirements` | the requirements as text, `"util, ui >=2.0"`, or NULL (in Lua's plugin list, the field `requires`) |
| `luakit` | the plugin's LuaKit constraint, or NULL |
| `app` | its application API constraint, or NULL |

The status says whether it's compatible. Metadata that doesn't read fails as it would in
a scan (`LUAKIT_ERR_SYNTAX`, `LUAKIT_ERR_TYPE`, ...), and `out` is left empty. If the
metadata reads but the plugin wouldn't load, `out` is filled and `out->error` says why:

| Status | Why |
|---|---|
| `LUAKIT_ERR_PLUGIN` | the `luakit` or `app` constraint doesn't fit, or a requirement has a version that doesn't |
| `LUAKIT_ERR_NOT_FOUND` | a requirement isn't among the discovered plugins, or `path` isn't a plugin |
| `LUAKIT_ERR_EXISTS` | a different discovered plugin already has this id |

Inspecting a plugin that was already discovered from the same path is fine and isn't a
clash. The strings in `out` stay valid until the next `luakit_plugin_inspect` or
`luakit_free`. The plugin's files are only read, so the dialog can copy the plugin into
a plugin directory afterwards and call `luakit_plugin_refresh`.

## Lifetime, memory and threads

- All plugin data lives in the kit's Lua registry and is released by `luakit_free`.
- LuaKit holds no references to a plugin's functions or environment after it's unloaded,
  so they're collected normally. LuaKit was tested to make sure load/unload cycles don't
  grow memory, and that running out of memory at any point leaves no orphaned callbacks
  and no leaks.
- One thread per kit, as for everything else in LuaKit.

## Not covered yet

- Plugins aren't sandboxed and don't get separate Lua states (see Trust).
- Versions are checked but never resolved: there is one copy of each id, and LuaKit
  doesn't search for a fitting version, download or update anything.
- Plugins have no API for each other. They share functions through `_G` on purpose, or
  through application functions.
- Nothing watches plugin files. The application calls `luakit_plugin_refresh` when it
  wants, and change detection covers `plugin.lua` and the entry file only.
- From Lua, plugins can only be listed, enabled and disabled. Loading and unloading from
  Lua is up to the application and its own binding.
- Code outside the plugin's environment that the application calls directly later (a
  function from a module loaded through the global `require`, stored by the
  application) runs as nobody's. Modules in the plugin's own directory don't have this
  problem.
