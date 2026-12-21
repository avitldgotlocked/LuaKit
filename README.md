# LuaKit

LuaKit is a small C99 library for embedding Lua in native applications. It provides the
Lua infrastructure every scriptable C program ends up writing for itself:
- a safely managed Lua state
- C functions exposed to Lua
- Lua files as configuration and as themes
- events that scripts subscribe to
- plugins that can be loaded and unloaded cleanly

## What it does, and what it doesn't

LuaKit handles everything and doesn't get in your way. It never
decides what your configuration keys, theme properties, events or plugin APIs mean. It
draws nothing, watches no files, and depends only on libc and Lua.

| Module | Header | What it gives you |
|---|---|---|
| Core | [`core.h`](docs/core.md) | Lua states (any number, fully independent), chosen standard libraries, running files and strings, errors as text and status codes, a custom allocator, out-of-memory safety |
| Bindings | [`bindings.h`](docs/bindings.md) | C functions as globals or in namespaces (`app.fn`, `app.sub.fn`), with conflict checks |
| Configuration | [`config.h`](docs/config.md) | Lua configuration files, read by dotted path with your defaults and type checks; read-only access from Lua |
| Events | [`events.h`](docs/events.md) | `on`/`off` for scripts, events emitted from C with typed arguments (including your own objects), callback results (vetoes, replacement values), defined behavior for errors and reentrancy |
| Theme | [`theme.h`](docs/theme.md) | A theme file, optionally over a base theme with recursive inheritance, read by dotted path; color parsing; a change event |
| Plugins | [`plugin.h`](docs/plugin.md) | Plugin discovery, metadata, requirements and version checks, enable/disable, load/unload with `init`/`shutdown`, cleanup of each plugin's callbacks and of your own resources, refresh |

Plugins are trusted code that runs in your application's Lua state. LuaKit keeps it's
globals and callbacks apart and cleans up after them, but it doesn't sandbox them (see
[plugin.md](docs/plugin.md#trust)).

Each module's documentation (below) has further examples.

## Building

Requirements: a C99 compiler, CMake 3.16+, and Lua 5.4 or 5.5 development files. Windows
builds come with Lua 5.5 compiled in.

```
cmake -S . -B build && cmake --build build
```

or `make` and `sudo make install`.
Lua is found with pkg-config, taken from `-DLUAKIT_LUA_DIR=/prefix`, or compiled into
LuaKit from its sources (`-DLUAKIT_LUA_FETCH=ON`, the default on Windows).
`-DLUAKIT_SHARED=ON` builds a shared library. See
[docs/building.md](docs/building.md) for all options.

## Documentation

- [docs/core.md](docs/core.md): instances, options, running code, errors, memory,
  versions, threads
- [docs/bindings.md](docs/bindings.md): registering C functions
- [docs/config.md](docs/config.md): configuration files, lookups, defaults, reloading
- [docs/events.md](docs/events.md): events, arguments, callback results, reentrancy
- [docs/theme.md](docs/theme.md): themes, base themes and inheritance, colors
- [docs/plugin.md](docs/plugin.md): plugin format, lifecycle, versions, ownership,
  refresh, trust
- [docs/building.md](docs/building.md): building, options, installing, consuming

A kit and everything in it belong to one thread at a time. Separate kits are
independent and may live on different threads, since LuaKit has no global mutable state.

### License
This software is licensed under the BSD 2-Clause License
