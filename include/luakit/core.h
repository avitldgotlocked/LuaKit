/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef LUAKIT_CORE_H
#define LUAKIT_CORE_H

#include <stddef.h>

#if defined(_WIN32) && defined(LUAKIT_DLL)
#if defined(LUAKIT_BUILDING)
#define LUAKIT_API __declspec(dllexport)
#else
#define LUAKIT_API __declspec(dllimport)
#endif
#elif defined(__GNUC__) || defined(__clang__)
#define LUAKIT_API __attribute__((visibility("default")))
#else
#define LUAKIT_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define LUAKIT_VERSION_MAJOR 1
#define LUAKIT_VERSION_MINOR 0
#define LUAKIT_VERSION_PATCH 1
#define LUAKIT_VERSION_STRING "1.0.1"

typedef struct luakit luakit_t;

struct lua_State;

typedef enum {
  LUAKIT_OK = 0,
  LUAKIT_ERR_MEMORY,
  LUAKIT_ERR_SYNTAX,
  LUAKIT_ERR_RUNTIME,
  LUAKIT_ERR_FILE,
  LUAKIT_ERR_ARGUMENT,
  LUAKIT_ERR_EXISTS,
  LUAKIT_ERR_MISSING,
  LUAKIT_ERR_TYPE,
  LUAKIT_ERR_NOT_FOUND,
  LUAKIT_ERR_PLUGIN,
  LUAKIT_ERR_STALE,
} luakit_status_t;

enum {
  LUAKIT_LIB_NONE = 0,
  LUAKIT_LIB_BASE = 1 << 0,
  LUAKIT_LIB_PACKAGE = 1 << 1,
  LUAKIT_LIB_COROUTINE = 1 << 2,
  LUAKIT_LIB_TABLE = 1 << 3,
  LUAKIT_LIB_IO = 1 << 4,
  LUAKIT_LIB_OS = 1 << 5,
  LUAKIT_LIB_STRING = 1 << 6,
  LUAKIT_LIB_MATH = 1 << 7,
  LUAKIT_LIB_UTF8 = 1 << 8,
  LUAKIT_LIB_DEBUG = 1 << 9,
  LUAKIT_LIB_SAFE = LUAKIT_LIB_BASE | LUAKIT_LIB_COROUTINE | LUAKIT_LIB_TABLE |
                    LUAKIT_LIB_STRING | LUAKIT_LIB_MATH | LUAKIT_LIB_UTF8,
  LUAKIT_LIB_ALL = (1 << 10) - 1,
};

typedef void *(*luakit_alloc_fn)(void *data, void *ptr, size_t osize, size_t nsize);

typedef void (*luakit_error_fn)(luakit_t *kit, luakit_status_t status, const char *message,
                                void *data);

typedef struct {
  unsigned int libs;
  int traceback;
  luakit_error_fn on_error;
  void *error_data;
  luakit_alloc_fn alloc;
  void *alloc_data;
} luakit_options_t;

LUAKIT_API void luakit_options_init(luakit_options_t *opts);

LUAKIT_API luakit_t *luakit_new(const luakit_options_t *opts);

LUAKIT_API void luakit_free(luakit_t *kit);

LUAKIT_API luakit_status_t luakit_run_string(luakit_t *kit, const char *code, const char *chunk);

LUAKIT_API luakit_status_t luakit_run_file(luakit_t *kit, const char *path);

LUAKIT_API const char *luakit_error(const luakit_t *kit);

LUAKIT_API luakit_status_t luakit_status(const luakit_t *kit);

LUAKIT_API void luakit_clear_error(luakit_t *kit);

LUAKIT_API const char *luakit_status_name(luakit_status_t status);

LUAKIT_API struct lua_State *luakit_state(luakit_t *kit);

LUAKIT_API int luakit_depth(const luakit_t *kit);

LUAKIT_API const char *luakit_lua_version(void);

LUAKIT_API const char *luakit_version(void);

LUAKIT_API luakit_status_t luakit_version_satisfies(const char *version, const char *constraint,
                                                    int *ok);

#ifdef __cplusplus
}
#endif

#endif
