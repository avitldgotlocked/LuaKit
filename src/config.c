/* SPDX-License-Identifier: BSD-2-Clause */
#include "internal.h"

#include <string.h>

#include "luakit/config.h"

static const char k_key = 0;

luakit_status_t luakit_config_load(luakit_t *kit, const char *path) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  if (!path) {
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT, "luakit_config_load: path is NULL");
  }
  luakit_load_t ld = {NULL, 0, path, LUA_OK};
  return luakit_internal_load_table(kit, &ld, &k_key, "config");
}

luakit_status_t luakit_config_load_string(luakit_t *kit, const char *code, const char *chunk) {
  if (!kit) {
    return LUAKIT_ERR_ARGUMENT;
  }
  luakit_clear_error(kit);
  if (!code) {
    return luakit_internal_fail(kit, LUAKIT_ERR_ARGUMENT,
                                "luakit_config_load_string: code is NULL");
  }
  luakit_load_t ld = {code, strlen(code), chunk ? chunk : "=config", LUA_OK};
  return luakit_internal_load_table(kit, &ld, &k_key, "config");
}

luakit_status_t luakit_config_lookup_string(luakit_t *kit, const char *path, const char **out) {
  return luakit_internal_lookup(kit, &k_key, "config", path, LUAKIT_WANT_STRING, out);
}

luakit_status_t luakit_config_lookup_integer(luakit_t *kit, const char *path, long long *out) {
  return luakit_internal_lookup(kit, &k_key, "config", path, LUAKIT_WANT_INTEGER, out);
}

luakit_status_t luakit_config_lookup_number(luakit_t *kit, const char *path, double *out) {
  return luakit_internal_lookup(kit, &k_key, "config", path, LUAKIT_WANT_NUMBER, out);
}

luakit_status_t luakit_config_lookup_boolean(luakit_t *kit, const char *path, int *out) {
  return luakit_internal_lookup(kit, &k_key, "config", path, LUAKIT_WANT_BOOLEAN, out);
}

const char *luakit_config_get_string(luakit_t *kit, const char *path, const char *fallback) {
  const char *v;
  return luakit_config_lookup_string(kit, path, &v) == LUAKIT_OK ? v : fallback;
}

long long luakit_config_get_integer(luakit_t *kit, const char *path, long long fallback) {
  long long v;
  return luakit_config_lookup_integer(kit, path, &v) == LUAKIT_OK ? v : fallback;
}

double luakit_config_get_number(luakit_t *kit, const char *path, double fallback) {
  double v;
  return luakit_config_lookup_number(kit, path, &v) == LUAKIT_OK ? v : fallback;
}

int luakit_config_get_boolean(luakit_t *kit, const char *path, int fallback) {
  int v;
  return luakit_config_lookup_boolean(kit, path, &v) == LUAKIT_OK ? v : fallback;
}

luakit_status_t luakit_config_push_table(luakit_t *kit, const char *path) {
  return luakit_internal_lookup(kit, &k_key, "config", path, LUAKIT_WANT_TABLE,
                                (void *)&k_key);
}

int luakit_lua_config_get(lua_State *L) {
  return luakit_internal_lua_get(L, &k_key, "config");
}
