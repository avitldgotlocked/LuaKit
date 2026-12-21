/* SPDX-License-Identifier: BSD-2-Clause */
#include "internal.h"

#include <string.h>

typedef struct {
  long part[3];
  const char *pre;
  size_t prelen;
} version_t;

static int is_digit(char c) {
  return c >= '0' && c <= '9';
}

static int parse_version(const char *s, const char *end, version_t *v) {
  memset(v, 0, sizeof(*v));
  int n = 0;
  while (n < 3) {
    if (s >= end || !is_digit(*s)) {
      return 0;
    }
    long x = 0;
    while (s < end && is_digit(*s)) {
      if (x > 100000000L) {
        return 0;
      }
      x = x * 10 + (*s++ - '0');
    }
    v->part[n++] = x;
    if (s < end && *s == '.') {
      s++;
      continue;
    }
    break;
  }
  if (s < end && *s == '-') {
    const char *p = ++s;
    while (s < end && *s != '+') {
      s++;
    }
    if (s == p) {
      return 0;
    }
    v->pre = p;
    v->prelen = (size_t)(s - p);
  }
  if (s < end && *s == '+') {
    if (++s >= end) {
      return 0;
    }
    s = end;
  }
  return s == end;
}

static int compare(const version_t *a, const version_t *b) {
  for (int i = 0; i < 3; i++) {
    if (a->part[i] != b->part[i]) {
      return a->part[i] < b->part[i] ? -1 : 1;
    }
  }
  if (!a->pre || !b->pre) {
    return (a->pre != NULL) == (b->pre != NULL) ? 0 : a->pre ? -1 : 1;
  }
  size_t n = a->prelen < b->prelen ? a->prelen : b->prelen;
  int c = memcmp(a->pre, b->pre, n);
  if (c == 0 && a->prelen != b->prelen) {
    c = a->prelen < b->prelen ? -1 : 1;
  }
  return c < 0 ? -1 : c > 0;
}

static int check_one(const version_t *v, const char *s, const char *end) {
  if (end - s == 1 && *s == '*') {
    return 1;
  }
  char op[3] = {0};
  if (*s == '^' || *s == '~') {
    op[0] = *s++;
  } else {
    size_t k = 0;
    while (s < end && k < 2 && strchr("=!<>", *s)) {
      op[k++] = *s++;
    }
  }
  version_t want;
  if (!parse_version(s, end, &want)) {
    return -1;
  }
  int c = compare(v, &want);
  if (op[0] == '^' || op[0] == '~') {
    if (c < 0) {
      return 0;
    }
    version_t below = want;
    below.pre = NULL;
    if (op[0] == '^' && want.part[0] > 0) {
      below.part[0]++, below.part[1] = 0, below.part[2] = 0;
    } else {
      below.part[1]++, below.part[2] = 0;
    }
    return compare(v, &below) < 0;
  }
  if (!op[0] || strcmp(op, "=") == 0 || strcmp(op, "==") == 0) {
    return c == 0;
  }
  if (strcmp(op, "!=") == 0) {
    return c != 0;
  }
  if (strcmp(op, ">") == 0) {
    return c > 0;
  }
  if (strcmp(op, ">=") == 0) {
    return c >= 0;
  }
  if (strcmp(op, "<") == 0) {
    return c < 0;
  }
  if (strcmp(op, "<=") == 0) {
    return c <= 0;
  }
  return -1;
}

int luakit_internal_version_valid(const char *version) {
  version_t v;
  return version && parse_version(version, version + strlen(version), &v);
}

int luakit_internal_constraint_check(const char *version, const char *constraint) {
  version_t v;
  if (!version || !constraint || !parse_version(version, version + strlen(version), &v)) {
    return -1;
  }
  int result = 1, any = 0;
  for (const char *s = constraint;;) {
    while (*s == ' ' || *s == ',') {
      s++;
    }
    if (!*s) {
      break;
    }
    const char *end = s;
    while (*end && *end != ' ' && *end != ',') {
      end++;
    }
    const char *next = end;
    if (strspn(s, "=!<>^~") == (size_t)(end - s)) {
      while (*next == ' ') {
        next++;
      }
      while (*next && *next != ' ' && *next != ',') {
        next++;
      }
    }
    char buf[96] = {0};
    size_t n = 0;
    if ((size_t)(next - s) >= sizeof(buf)) {
      return -1;
    }
    for (const char *p = s; p < next; p++) {
      if (*p != ' ') {
        buf[n++] = *p;
      }
    }
    if (n == 0) {
      return -1;
    }
    int r = check_one(&v, buf, buf + n);
    if (r < 0) {
      return -1;
    }
    result = result && r;
    any = 1;
    s = next;
  }
  return any ? result : -1;
}

luakit_status_t luakit_version_satisfies(const char *version, const char *constraint, int *ok) {
  if (!ok) {
    return LUAKIT_ERR_ARGUMENT;
  }
  int r = luakit_internal_constraint_check(version, constraint);
  if (r < 0) {
    return LUAKIT_ERR_ARGUMENT;
  }
  *ok = r;
  return LUAKIT_OK;
}
