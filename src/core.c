/* SPDX-License-Identifier: BSD-2-Clause */
#include "internal.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <lauxlib.h>
#include <lualib.h>

const char luakit_internal_oom[] = "not enough memory";

typedef struct {
  unsigned int flag;
  const char *name;
  lua_CFunction open;
} lib_t;

static const lib_t k_libs[] = {
    {LUAKIT_LIB_BASE, LUA_GNAME, luaopen_base},
    {LUAKIT_LIB_PACKAGE, LUA_LOADLIBNAME, luaopen_package},
    {LUAKIT_LIB_COROUTINE, LUA_COLIBNAME, luaopen_coroutine},
    {LUAKIT_LIB_TABLE, LUA_TABLIBNAME, luaopen_table},
    {LUAKIT_LIB_IO, LUA_IOLIBNAME, luaopen_io},
    {LUAKIT_LIB_OS, LUA_OSLIBNAME, luaopen_os},
    {LUAKIT_LIB_STRING, LUA_STRLIBNAME, luaopen_string},
    {LUAKIT_LIB_MATH, LUA_MATHLIBNAME, luaopen_math},
    {LUAKIT_LIB_UTF8, LUA_UTF8LIBNAME, luaopen_utf8},
    {LUAKIT_LIB_DEBUG, LUA_DBLIBNAME, luaopen_debug},
};

static const char *const k_status_names[] = {
    [LUAKIT_OK] = "ok",
    [LUAKIT_ERR_MEMORY] = "out of memory",
    [LUAKIT_ERR_SYNTAX] = "syntax error",
    [LUAKIT_ERR_RUNTIME] = "runtime error",
    [LUAKIT_ERR_FILE] = "file error",
    [LUAKIT_ERR_ARGUMENT] = "invalid argument",
    [LUAKIT_ERR_EXISTS] = "name already in use",
    [LUAKIT_ERR_MISSING] = "value not set",
    [LUAKIT_ERR_TYPE] = "wrong type",
    [LUAKIT_ERR_NOT_FOUND] = "not found",
    [LUAKIT_ERR_PLUGIN] = "plugin error",
    [LUAKIT_ERR_STALE] = "stale reference",
};

static void *default_alloc(void *data, void *ptr, size_t osize, size_t nsize) {
  (void)data, (void)osize;
  if (nsize == 0) {
    free(ptr);
    return NULL;
  }
  return realloc(ptr, nsize);
}

static void *kit_alloc(luakit_t *kit, size_t size) {
  return kit->opts.alloc(kit->opts.alloc_data, NULL, 0, size);
}

static void kit_release(luakit_t *kit, void *ptr, size_t size) {
  if (ptr) {
    kit->opts.alloc(kit->opts.alloc_data, ptr, size, 0);
  }
}

static void drop_error(luakit_t *kit) {
  kit_release(kit, kit->error, kit->error_size);
  kit->error = NULL;
  kit->error_size = 0;
  kit->error_fixed = NULL;
}

luakit_status_t luakit_internal_fail(luakit_t *kit, luakit_status_t status,
                                     const char *message) {
  return luakit_internal_fail_prefixed(kit, status, "", message);
}

luakit_status_t luakit_internal_fail_prefixed(luakit_t *kit, luakit_status_t status,
                                              const char *prefix, const char *message) {
  drop_error(kit);
  kit->status = status;
  size_t np = strlen(prefix);
  size_t n = np + strlen(message) + 1;
  kit->error = kit_alloc(kit, n);
  if (kit->error) {
    memcpy(kit->error, prefix, np);
    memcpy(kit->error + np, message, n - np);
    kit->error_size = n;
  } else {
    kit->error_fixed = luakit_internal_oom;
  }
  if (kit->opts.on_error) {
    kit->opts.on_error(kit, status, luakit_error(kit), kit->opts.error_data);
  }
  return status;
}

luakit_status_t luakit_internal_fail_top(luakit_t *kit, luakit_status_t status) {
  return luakit_internal_fail_top_prefixed(kit, status, "");
}

luakit_status_t luakit_internal_fail_top_prefixed(luakit_t *kit, luakit_status_t status,
                                                  const char *prefix) {
  lua_State *L = kit->L;
  char buf[128];
  const char *message;
  if (lua_type(L, -1) == LUA_TSTRING) {
    message = lua_tostring(L, -1);
  } else if (lua_isinteger(L, -1)) {
    snprintf(buf, sizeof(buf), LUA_INTEGER_FMT, (LUAI_UACINT)lua_tointeger(L, -1));
    message = buf;
  } else if (lua_type(L, -1) == LUA_TNUMBER) {
    snprintf(buf, sizeof(buf), LUA_NUMBER_FMT, (LUAI_UACNUMBER)lua_tonumber(L, -1));
    message = buf;
  } else {
    snprintf(buf, sizeof(buf), "(error object is a %s value)", luaL_typename(L, -1));
    message = buf;
  }
  status = luakit_internal_fail_prefixed(kit, status, prefix, message);
  lua_pop(L, 1);
  return status;
}

luakit_status_t luakit_internal_status(int rc) {
  switch (rc) {
  case LUA_OK:
    return LUAKIT_OK;
  case LUA_ERRSYNTAX:
    return LUAKIT_ERR_SYNTAX;
  case LUA_ERRMEM:
    return LUAKIT_ERR_MEMORY;
  case LUA_ERRFILE:
    return LUAKIT_ERR_FILE;
  default:
    return LUAKIT_ERR_RUNTIME;
  }
}

static int l_panic(lua_State *L) {
  const char *msg = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "(no message)";
  fprintf(stderr, "luakit: unprotected Lua error: %s\n", msg);
  return 0;
}

static int l_open_libs(lua_State *L) {
  unsigned int libs = (unsigned int)lua_tointeger(L, 1);
  for (size_t i = 0; i < sizeof(k_libs) / sizeof(k_libs[0]); i++) {
    if (libs & k_libs[i].flag) {
      luaL_requiref(L, k_libs[i].name, k_libs[i].open, 1);
      lua_pop(L, 1);
    }
  }
  return 0;
}

static lua_State *new_state(luakit_t *kit) {
#if LUA_VERSION_NUM >= 505
  return lua_newstate(kit->opts.alloc, kit->opts.alloc_data, luaL_makeseed(NULL));
#else
  return lua_newstate(kit->opts.alloc, kit->opts.alloc_data);
#endif
}

void luakit_options_init(luakit_options_t *opts) {
  if (!opts) {
    return;
  }
  memset(opts, 0, sizeof(*opts));
  opts->libs = LUAKIT_LIB_ALL;
  opts->traceback = 1;
}

luakit_t *luakit_new(const luakit_options_t *opts) {
  luakit_options_t c;
  if (opts) {
    c = *opts;
  } else {
    luakit_options_init(&c);
  }
  if (!c.alloc) {
    c.alloc = default_alloc;
    c.alloc_data = NULL;
  }
  luakit_t *kit = c.alloc(c.alloc_data, NULL, 0, sizeof(*kit));
  if (!kit) {
    return NULL;
  }
  memset(kit, 0, sizeof(*kit));
  kit->opts = c;
  kit->L = new_state(kit);
  if (!kit->L) {
    kit_release(kit, kit, sizeof(*kit));
    return NULL;
  }
  lua_atpanic(kit->L, l_panic);
  *(luakit_t **)lua_getextraspace(kit->L) = kit;
  lua_pushcfunction(kit->L, l_open_libs);
  lua_pushinteger(kit->L, (lua_Integer)c.libs);
  if (lua_pcall(kit->L, 1, 0, 0) != LUA_OK) {
    luakit_free(kit);
    return NULL;
  }
  return kit;
}

void luakit_free(luakit_t *kit) {
  if (!kit) {
    return;
  }
  if (kit->L) {
    lua_close(kit->L);
  }
  drop_error(kit);
  kit_release(kit, kit, sizeof(*kit));
}

typedef struct {
  FILE *f;
  int extra;
  char buffer[4096];
} reader_t;

static const char *read_chunk(lua_State *L, void *data, size_t *size) {
  (void)L;
  reader_t *r = data;
  if (r->extra) {
    r->extra = 0;
    *size = 1;
    r->buffer[0] = '\n';
    return r->buffer;
  }
  if (feof(r->f)) {
    return NULL;
  }
  *size = fread(r->buffer, 1, sizeof(r->buffer), r->f);
  return r->buffer;
}

static int file_error(lua_State *L, const char *what, int name, int saved) {
  const char *path = lua_tostring(L, name) + 1;
  lua_pushfstring(L, "cannot %s %s: %s", what, path, strerror(saved));
  lua_remove(L, name);
  return LUA_ERRFILE;
}

int luakit_internal_load_file(lua_State *L, const char *path) {
  lua_pushfstring(L, "@%s", path);
  int name = lua_gettop(L);
  reader_t r;
  r.extra = 0;
  r.f = luakit_internal_fopen(path, "rb");
  if (!r.f) {
    return file_error(L, "open", name, errno);
  }
  int c = getc(r.f);
  if (c == 0xEF && getc(r.f) == 0xBB && getc(r.f) == 0xBF) {
    c = getc(r.f);
  } else if (c == 0xEF) {
    rewind(r.f);
    c = getc(r.f);
  }
  if (c == '#') {
    while ((c = getc(r.f)) != EOF && c != '\n') {
    }
    r.extra = c == '\n';
  } else if (c != EOF) {
    ungetc(c, r.f);
  }
  int rc = lua_load(L, read_chunk, &r, lua_tostring(L, name), "t");
  int failed = ferror(r.f);
  int saved = errno;
  fclose(r.f);
  if (failed) {
    lua_settop(L, name);
    return file_error(L, "read", name, saved);
  }
  lua_remove(L, name);
  return rc;
}

static int l_load(lua_State *L) {
  luakit_load_t *ld = lua_touserdata(L, 1);
  if (ld->code) {
    ld->rc = luaL_loadbufferx(L, ld->code, ld->len, ld->name, "t");
  } else {
    ld->rc = luakit_internal_load_file(L, ld->name);
  }
  return 1;
}

static int l_traceback(lua_State *L) {
  const char *msg = lua_tostring(L, 1);
  if (!msg) {
    msg = luaL_tolstring(L, 1, NULL);
  }
  luaL_traceback(L, L, msg, 1);
  return 1;
}

luakit_status_t luakit_internal_load(luakit_t *kit, luakit_load_t *ld) {
  lua_State *L = kit->L;
  lua_pushcfunction(L, l_load);
  lua_pushlightuserdata(L, ld);
  int rc = lua_pcall(L, 1, 1, 0);
  if (rc == LUA_OK) {
    rc = ld->rc;
  }
  return rc == LUA_OK ? LUAKIT_OK : luakit_internal_fail_top(kit, luakit_internal_status(rc));
}

int luakit_internal_pcall(luakit_t *kit, int nargs, int nresults) {
  lua_State *L = kit->L;
  int handler = 0;
  if (kit->opts.traceback) {
    handler = lua_gettop(L) - nargs;
    lua_pushcfunction(L, l_traceback);
    lua_insert(L, handler);
  }
  kit->depth++;
  int rc = lua_pcall(L, nargs, nresults, handler);
  kit->depth--;
  if (handler) {
    lua_remove(L, handler);
  }
  return rc;
}

luakit_status_t luakit_internal_call(luakit_t *kit) {
  int rc = luakit_internal_pcall(kit, 0, 0);
  if (rc != LUA_OK) {
    return luakit_internal_fail_top(kit, luakit_internal_status(rc));
  }
  return LUAKIT_OK;
}

static luakit_status_t run(luakit_t *kit, luakit_load_t *ld) {
  if (!lua_checkstack(kit->L, 3)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  luakit_status_t status = luakit_internal_load(kit, ld);
  if (status != LUAKIT_OK) {
    return status;
  }
  return luakit_internal_call(kit);
}

luakit_status_t luakit_run_string(luakit_t *kit, const char *code, const char *chunk) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  if (!code) {
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, "luakit_run_string: code is NULL");
  }
  luakit_load_t ld = {code, strlen(code), chunk ? chunk : "=luakit", LUA_OK};
  return run(kit, &ld);
}

luakit_status_t luakit_run_file(luakit_t *kit, const char *path) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  if (!path) {
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, "luakit_run_file: path is NULL");
  }
  luakit_load_t ld = {NULL, 0, path, LUA_OK};
  return run(kit, &ld);
}

const char *luakit_error(const luakit_t *kit) {
  if (!kit) {
    return "";
  }
  if (kit->error) {
    return kit->error;
  }
  return kit->error_fixed ? kit->error_fixed : "";
}

luakit_status_t luakit_status(const luakit_t *kit) {
  return kit ? kit->status : LUAKIT_ERR_ARGUMENT;
}

void luakit_clear_error(luakit_t *kit) {
  if (kit) {
    drop_error(kit);
    kit->status = LUAKIT_OK;
  }
}

const char *luakit_status_name(luakit_status_t status) {
  if ((unsigned)status >= sizeof(k_status_names) / sizeof(k_status_names[0])) {
    return "unknown status";
  }
  return k_status_names[status];
}

int luakit_depth(const luakit_t *kit) {
  return kit ? kit->depth : 0;
}

struct lua_State *luakit_state(luakit_t *kit) {
  return kit ? kit->L : NULL;
}

const char *luakit_version(void) {
  return LUAKIT_VERSION_STRING;
}

const char *luakit_lua_version(void) {
  return LUA_VERSION;
}
