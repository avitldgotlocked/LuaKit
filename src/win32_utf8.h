/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef LUAKIT_WIN32_UTF8_H
#define LUAKIT_WIN32_UTF8_H

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <errno.h>
#include <io.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <windows.h>


static inline wchar_t *luakit_w32_wide(const char *s) {
  if (!s) {
    return NULL;
  }
  int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, NULL, 0);
  if (n <= 0) {
    return NULL;
  }
  wchar_t *w = malloc((size_t)n * sizeof(wchar_t));
  if (w && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, w, n) <= 0) {
    free(w);
    w = NULL;
  }
  return w;
}

static inline char *luakit_w32_utf8(const wchar_t *w) {
  int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
  if (n <= 0) {
    return NULL;
  }
  char *s = malloc((size_t)n);
  if (s && WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL) <= 0) {
    free(s);
    s = NULL;
  }
  return s;
}

static inline void luakit_w32_free2(wchar_t *a, wchar_t *b) {
  int e = errno;
  free(a);
  free(b);
  errno = e;
}

static inline FILE *luakit_w32_fopen(const char *path, const char *mode) {
  wchar_t *wp = luakit_w32_wide(path), *wm = luakit_w32_wide(mode);
  FILE *f = wp && wm ? _wfopen(wp, wm) : fopen(path, mode);
  luakit_w32_free2(wp, wm);
  return f;
}

static inline FILE *luakit_w32_freopen(const char *path, const char *mode, FILE *stream) {
  wchar_t *wp = luakit_w32_wide(path), *wm = luakit_w32_wide(mode);
  FILE *f = wp && wm ? _wfreopen(wp, wm, stream) : freopen(path, mode, stream);
  luakit_w32_free2(wp, wm);
  return f;
}

static inline int luakit_w32_remove(const char *path) {
  wchar_t *wp = luakit_w32_wide(path);
  int r = wp ? _wremove(wp) : remove(path);
  luakit_w32_free2(wp, NULL);
  return r;
}

static inline int luakit_w32_rename(const char *from, const char *to) {
  wchar_t *wf = luakit_w32_wide(from), *wt = luakit_w32_wide(to);
  int r = wf && wt ? _wrename(wf, wt) : rename(from, to);
  luakit_w32_free2(wf, wt);
  return r;
}

static inline int luakit_w32_system(const char *command) {
  if (!command) {
    return system(NULL);
  }
  wchar_t *wc = luakit_w32_wide(command);
  int r = wc ? _wsystem(wc) : system(command);
  luakit_w32_free2(wc, NULL);
  return r;
}

static inline FILE *luakit_w32_popen(const char *command, const char *mode) {
  wchar_t *wc = luakit_w32_wide(command), *wm = luakit_w32_wide(mode);
  FILE *f = wc && wm ? _wpopen(wc, wm) : _popen(command, mode);
  luakit_w32_free2(wc, wm);
  return f;
}

static inline BOOL CALLBACK luakit_w32_slot_init(PINIT_ONCE once, PVOID param, PVOID *ctx) {
  (void)once, (void)ctx;
  *(DWORD *)param = TlsAlloc();
  return TRUE;
}

static inline char *luakit_w32_getenv(const char *name) {
  static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
  static DWORD slot = TLS_OUT_OF_INDEXES;
  InitOnceExecuteOnce(&once, luakit_w32_slot_init, &slot, NULL);
  if (slot == TLS_OUT_OF_INDEXES) {
    return NULL;
  }
  wchar_t *wn = luakit_w32_wide(name);
  if (!wn) {
    return getenv(name);
  }
  DWORD n = GetEnvironmentVariableW(wn, NULL, 0);
  wchar_t *wv = n ? malloc((size_t)n * sizeof(wchar_t)) : NULL;
  char *v = NULL;
  if (wv && GetEnvironmentVariableW(wn, wv, n) < n) {
    v = luakit_w32_utf8(wv);
  }
  luakit_w32_free2(wn, wv);
  if (!v) {
    return NULL;
  }
  free(TlsGetValue(slot));
  TlsSetValue(slot, v);
  return v;
}

static inline HMODULE luakit_w32_LoadLibraryExA(const char *path, HANDLE file, DWORD flags) {
  wchar_t *wp = luakit_w32_wide(path);
  HMODULE m = wp ? LoadLibraryExW(wp, file, flags) : LoadLibraryExA(path, file, flags);
  DWORD e = GetLastError();
  free(wp);
  SetLastError(e);
  return m;
}

static inline DWORD luakit_w32_GetModuleFileNameA(HMODULE module, char *buffer, DWORD size) {
  wchar_t *w = malloc(32768 * sizeof(wchar_t));
  DWORD n = w ? GetModuleFileNameW(module, w, 32768) : 0;
  char *s = n && n < 32768 ? luakit_w32_utf8(w) : NULL;
  free(w);
  if (!s) {
    return 0;
  }
  size_t len = strlen(s);
  if (len >= size) {
    free(s);
    SetLastError(ERROR_INSUFFICIENT_BUFFER);
    return 0;
  }
  memcpy(buffer, s, len + 1);
  free(s);
  return (DWORD)len;
}

#ifdef LUAKIT_W32_REDIRECT
#define fopen luakit_w32_fopen
#define freopen luakit_w32_freopen
#define remove luakit_w32_remove
#define rename luakit_w32_rename
#define system luakit_w32_system
#define _popen luakit_w32_popen
#define getenv luakit_w32_getenv
#define LoadLibraryExA luakit_w32_LoadLibraryExA
#define GetModuleFileNameA luakit_w32_GetModuleFileNameA
#endif

#endif

#endif
