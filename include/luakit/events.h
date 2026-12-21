/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef LUAKIT_EVENTS_H
#define LUAKIT_EVENTS_H

#include "luakit/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  LUAKIT_VALUE_NIL,
  LUAKIT_VALUE_STRING,
  LUAKIT_VALUE_INTEGER,
  LUAKIT_VALUE_NUMBER,
  LUAKIT_VALUE_BOOLEAN,
  LUAKIT_VALUE_PUSH,
  LUAKIT_VALUE_OTHER,
} luakit_value_type_t;

typedef void (*luakit_push_fn)(struct lua_State *L, void *data);

typedef struct {
  luakit_value_type_t type;
  union {
    const char *string;
    long long integer;
    double number;
    int boolean;
    struct {
      luakit_push_fn fn;
      void *data;
    } push;
  } value;
} luakit_value_t;

static inline luakit_value_t luakit_value_nil(void) {
  luakit_value_t a;
  a.type = LUAKIT_VALUE_NIL;
  a.value.integer = 0;
  return a;
}

static inline luakit_value_t luakit_value_string(const char *s) {
  luakit_value_t a;
  a.type = LUAKIT_VALUE_STRING;
  a.value.string = s;
  return a;
}

static inline luakit_value_t luakit_value_integer(long long i) {
  luakit_value_t a;
  a.type = LUAKIT_VALUE_INTEGER;
  a.value.integer = i;
  return a;
}

static inline luakit_value_t luakit_value_number(double n) {
  luakit_value_t a;
  a.type = LUAKIT_VALUE_NUMBER;
  a.value.number = n;
  return a;
}

static inline luakit_value_t luakit_value_boolean(int b) {
  luakit_value_t a;
  a.type = LUAKIT_VALUE_BOOLEAN;
  a.value.boolean = b;
  return a;
}

static inline luakit_value_t luakit_value_push(luakit_push_fn fn, void *data) {
  luakit_value_t a;
  a.type = LUAKIT_VALUE_PUSH;
  a.value.push.fn = fn;
  a.value.push.data = data;
  return a;
}

#define LUAKIT_EVENT_MAX_ARGS 64
LUAKIT_API luakit_status_t luakit_event_emit(luakit_t *kit, const char *event,
                                             const luakit_value_t *args,
                                             size_t nargs);

#define LUAKIT_EVENT_CONTINUE 0
#define LUAKIT_EVENT_STOP 1

typedef int (*luakit_result_fn)(luakit_t *kit, const luakit_value_t *values, size_t nvalues,
                                void *data);

LUAKIT_API luakit_status_t luakit_event_emit_results(luakit_t *kit, const char *event,
                                                     const luakit_value_t *args, size_t nargs,
                                                     luakit_result_fn on_result, void *data);

LUAKIT_API luakit_status_t luakit_event_clear(luakit_t *kit, const char *event);

LUAKIT_API int luakit_lua_event_on(struct lua_State *L);
LUAKIT_API int luakit_lua_event_off(struct lua_State *L);

#ifdef __cplusplus
}
#endif

#endif
