/* SPDX-License-Identifier: BSD-2-Clause */
#include "internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <lauxlib.h>

#include "luakit/config.h"

#define MAX_DEPTH 200

typedef struct {
  lua_State *L;
  int slot;
  char *p;
  size_t len, cap;
} out_t;

typedef struct {
  out_t *b;
  int seen;
  int path;
} writer_t;

static void out_init(lua_State *L, out_t *o) {
  o->L = L;
  o->cap = 256;
  o->len = 0;
  o->p = lua_newuserdatauv(L, o->cap, 0);
  o->slot = lua_gettop(L);
}

static void out_add(out_t *o, const char *s, size_t n) {
  if (n > o->cap - o->len) {
    size_t cap = o->cap;
    while (n > cap - o->len) {
      if (cap > ((size_t)-1) / 2) {
        luaL_error(o->L, "serialized text too large");
      }
      cap *= 2;
    }
    char *p = lua_newuserdatauv(o->L, cap, 0);
    memcpy(p, o->p, o->len);
    lua_replace(o->L, o->slot);
    o->p = p;
    o->cap = cap;
  }
  memcpy(o->p + o->len, s, n);
  o->len += n;
}

static void out_str(out_t *o, const char *s) {
  out_add(o, s, strlen(s));
}

static void out_char(out_t *o, char c) {
  out_add(o, &c, 1);
}

static const char *const k_keywords[] = {
    "and",   "break", "do",  "else", "elseif", "end",    "false", "for",  "function",
    "goto",  "if",    "in",  "local", "nil",   "not",    "or",    "repeat", "return",
    "then",  "true",  "until", "while", NULL};

static int is_identifier(const char *s, size_t n) {
  if (n == 0 || !((s[0] >= 'a' && s[0] <= 'z') || (s[0] >= 'A' && s[0] <= 'Z') || s[0] == '_')) {
    return 0;
  }
  for (size_t i = 1; i < n; i++) {
    char c = s[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
          c == '_')) {
      return 0;
    }
  }
  for (int i = 0; k_keywords[i]; i++) {
    if (strlen(k_keywords[i]) == n && memcmp(k_keywords[i], s, n) == 0) {
      return 0;
    }
  }
  return 1;
}

static void put_string(out_t *b, const char *s, size_t n) {
  out_char(b, '"');
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    char esc[8];
    switch (c) {
    case '"':
      out_str(b, "\\\"");
      break;
    case '\\':
      out_str(b, "\\\\");
      break;
    case '\n':
      out_str(b, "\\n");
      break;
    case '\t':
      out_str(b, "\\t");
      break;
    case '\r':
      out_str(b, "\\r");
      break;
    default:
      if (c < 32 || c == 127) {
        int next_digit = i + 1 < n && s[i + 1] >= '0' && s[i + 1] <= '9';
        snprintf(esc, sizeof(esc), next_digit ? "\\%03u" : "\\%u", c);
        out_str(b, esc);
      } else {
        out_char(b, (char)c);
      }
    }
  }
  out_char(b, '"');
}

static void put_number(lua_State *L, out_t *b, int i) {
  char buf[64];
  if (lua_isinteger(L, i)) {
    lua_Integer v = lua_tointeger(L, i);
    if (v == LUA_MININTEGER) {
      snprintf(buf, sizeof(buf), "(%lld - 1)", (long long)(v + 1));
    } else {
      snprintf(buf, sizeof(buf), "%lld", (long long)v);
    }
  } else {
    double d = (double)lua_tonumber(L, i);
    if (d != d) {
      strcpy(buf, "0/0");
    } else if (isinf(d)) {
      strcpy(buf, d > 0 ? "1/0" : "-1/0");
    } else {
      for (int prec = 15; prec <= 17; prec++) {
        snprintf(buf, sizeof(buf), "%.*g", prec, d);
        if (strtod(buf, NULL) == d) {
          break;
        }
      }
      for (char *p = buf; *p; p++) {
        if (*p == ',') {
          *p = '.';
        }
      }
      if (!strpbrk(buf, ".eEn")) {
        strcat(buf, ".0");
      }
    }
  }
  out_str(b, buf);
}

static void put_key_scalar(lua_State *L, out_t *b, int k) {
  if (lua_type(L, k) == LUA_TNUMBER) {
    put_number(L, b, k);
  } else {
    out_str(b, lua_toboolean(L, k) ? "true" : "false");
  }
}

static void indent(out_t *b, int depth) {
  for (int i = 0; i < depth; i++) {
    out_str(b, "  ");
  }
}

static const char *path_text(lua_State *L, int path) {
  out_t o;
  out_init(L, &o);
  lua_Integer n = (lua_Integer)lua_rawlen(L, path);
  for (lua_Integer i = 1; i <= n; i++) {
    lua_rawgeti(L, path, i);
    size_t len = 0;
    const char *k = lua_type(L, -1) == LUA_TSTRING ? lua_tolstring(L, -1, &len) : NULL;
    if (k && is_identifier(k, len)) {
      if (i > 1) {
        out_char(&o, '.');
      }
      out_add(&o, k, len);
    } else {
      out_char(&o, '[');
      if (k) {
        put_string(&o, k, len);
      } else {
        put_key_scalar(L, &o, lua_gettop(L));
      }
      out_char(&o, ']');
    }
    lua_pop(L, 1);
  }
  lua_pushlstring(L, o.p, o.len);
  return lua_tostring(L, -1);
}

static void fail(lua_State *L, writer_t *w, const char *what) {
  if (lua_rawlen(L, w->path) == 0) {
    luaL_error(L, "cannot serialize %s", what);
  }
  const char *where = path_text(L, w->path);
  luaL_error(L, "cannot serialize %s at '%s'", what, where);
}

static int compare_keys(lua_State *L, int a, int b) {
  int ta = lua_type(L, a), tb = lua_type(L, b);
  if (ta != tb) {
    return ta == LUA_TNUMBER ? 1 : ta == LUA_TBOOLEAN && tb != LUA_TNUMBER ? 1 : 0;
  }
  if (ta == LUA_TBOOLEAN) {
    return !lua_toboolean(L, a) && lua_toboolean(L, b);
  }
  return lua_compare(L, a, b, LUA_OPLT);
}

static void sort_keys(lua_State *L, int keys) {
  lua_Integer n = (lua_Integer)lua_rawlen(L, keys);
  for (lua_Integer i = 2; i <= n; i++) {
    lua_rawgeti(L, keys, i);
    lua_Integer j = i - 1;
    while (j >= 1) {
      lua_rawgeti(L, keys, j);
      if (!compare_keys(L, -2, -1)) {
        lua_pop(L, 1);
        break;
      }
      lua_rawseti(L, keys, j + 1);
      j--;
    }
    lua_rawseti(L, keys, j + 1);
  }
}

static void put_value(lua_State *L, writer_t *w, int v, int depth);

static void put_table(lua_State *L, writer_t *w, int t, int depth) {
  out_t *b = w->b;
  if (depth > MAX_DEPTH) {
    fail(L, w, "a table nested this deeply");
  }
  lua_pushvalue(L, t);
  if (lua_rawget(L, w->seen) != LUA_TNIL) {
    fail(L, w, "a table that contains itself");
  }
  lua_pop(L, 1);
  lua_pushvalue(L, t);
  lua_pushboolean(L, 1);
  lua_rawset(L, w->seen);

  lua_Integer n = 0;
  while (lua_rawgeti(L, t, n + 1) != LUA_TNIL) {
    lua_pop(L, 1);
    n++;
  }
  lua_pop(L, 1);
  lua_newtable(L);
  int keys = lua_gettop(L);
  lua_pushnil(L);
  while (lua_next(L, t)) {
    lua_pop(L, 1);
    if (lua_isinteger(L, -1)) {
      lua_Integer k = lua_tointeger(L, -1);
      if (k >= 1 && k <= n) {
        continue;
      }
    }
    int kt = lua_type(L, -1);
    if (kt != LUA_TSTRING && kt != LUA_TNUMBER && kt != LUA_TBOOLEAN) {
      fail(L, w, lua_pushfstring(L, "a %s key", luaL_typename(L, -1)));
    }
    lua_pushvalue(L, -1);
    lua_rawseti(L, keys, (lua_Integer)lua_rawlen(L, keys) + 1);
  }
  sort_keys(L, keys);
  lua_Integer nk = (lua_Integer)lua_rawlen(L, keys);
  if (n == 0 && nk == 0) {
    out_str(b, "{}");
  } else {
    out_str(b, "{\n");
    lua_Integer plen = (lua_Integer)lua_rawlen(L, w->path);
    for (lua_Integer i = 1; i <= n; i++) {
      indent(b, depth + 1);
      lua_pushinteger(L, i);
      lua_rawseti(L, w->path, plen + 1);
      lua_rawgeti(L, t, i);
      put_value(L, w, lua_gettop(L), depth + 1);
      lua_pop(L, 1);
      out_str(b, ",\n");
    }
    for (lua_Integer i = 1; i <= nk; i++) {
      indent(b, depth + 1);
      lua_rawgeti(L, keys, i);
      int k = lua_gettop(L);
      size_t len = 0;
      const char *ks = lua_type(L, k) == LUA_TSTRING ? lua_tolstring(L, k, &len) : NULL;
      if (ks && is_identifier(ks, len)) {
        out_add(b, ks, len);
      } else {
        out_char(b, '[');
        if (lua_type(L, k) == LUA_TSTRING) {
          const char *s = lua_tolstring(L, k, &len);
          put_string(b, s, len);
        } else {
          put_key_scalar(L, b, k);
        }
        out_char(b, ']');
      }
      out_str(b, " = ");
      lua_pushvalue(L, k);
      lua_rawseti(L, w->path, plen + 1);
      lua_pushvalue(L, k);
      lua_rawget(L, t);
      put_value(L, w, lua_gettop(L), depth + 1);
      lua_pop(L, 2);
      out_str(b, ",\n");
    }
    lua_pushnil(L);
    lua_rawseti(L, w->path, plen + 1);
    indent(b, depth);
    out_char(b, '}');
  }
  lua_pop(L, 1);
  lua_pushvalue(L, t);
  lua_pushnil(L);
  lua_rawset(L, w->seen);
}

static void put_value(lua_State *L, writer_t *w, int v, int depth) {
  luaL_checkstack(L, 12, "table nested too deeply");
  switch (lua_type(L, v)) {
  case LUA_TNIL:
    out_str(w->b, "nil");
    break;
  case LUA_TBOOLEAN:
    out_str(w->b, lua_toboolean(L, v) ? "true" : "false");
    break;
  case LUA_TNUMBER:
    put_number(L, w->b, v);
    break;
  case LUA_TSTRING: {
    size_t n;
    const char *s = lua_tolstring(L, v, &n);
    put_string(w->b, s, n);
    break;
  }
  case LUA_TTABLE:
    put_table(L, w, v, depth);
    break;
  default:
    fail(L, w, lua_pushfstring(L, "a %s value", luaL_typename(L, v)));
  }
}

static int l_serialize(lua_State *L) {
  lua_settop(L, 1);
  lua_newtable(L);
  lua_newtable(L);
  out_t b;
  out_init(L, &b);
  writer_t w = {&b, 2, 3};
  put_value(L, &w, 1, 0);
  lua_pushlstring(L, b.p, b.len);
  return 1;
}

int luakit_lua_serialize(lua_State *L) {
  luaL_checkany(L, 1);
  lua_settop(L, 1);
  lua_pushcfunction(L, l_serialize);
  lua_insert(L, 1);
  if (lua_pcall(L, 1, 1, 0) != LUA_OK) {
    lua_pushnil(L);
    lua_insert(L, -2);
    return 2;
  }
  return 1;
}

luakit_status_t luakit_serialize(luakit_t *kit, int index) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  lua_State *L = kit->L;
  if (!lua_checkstack(L, 3)) {
    return luakit_internal_fail(kit, LUAKIT_ERR_MEMORY, luakit_internal_oom);
  }
  index = lua_absindex(L, index);
  lua_pushcfunction(L, l_serialize);
  lua_pushvalue(L, index);
  int rc = lua_pcall(L, 1, 1, 0);
  if (rc == LUA_OK) {
    return LUAKIT_OK;
  }
  return luakit_internal_fail_top(kit, rc == LUA_ERRMEM ? LUAKIT_ERR_MEMORY : LUAKIT_ERR_TYPE);
}
