/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "internal.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include "win32_utf8.h"
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

#ifdef _WIN32

struct luakit_dir {
  HANDLE find;
  WIN32_FIND_DATAW data;
  int pending;
  char *name;
};

FILE *luakit_internal_fopen(const char *path, const char *mode) {
  return luakit_w32_fopen(path, mode);
}

static int w32_errno(DWORD e) {
  switch (e) {
  case ERROR_FILE_NOT_FOUND:
  case ERROR_PATH_NOT_FOUND:
  case ERROR_INVALID_NAME:
  case ERROR_BAD_NETPATH:
    return ENOENT;
  case ERROR_ACCESS_DENIED:
    return EACCES;
  case ERROR_NOT_ENOUGH_MEMORY:
  case ERROR_OUTOFMEMORY:
    return ENOMEM;
  default:
    return EIO;
  }
}

luakit_dir_t *luakit_internal_opendir(const char *path, int *error) {
  wchar_t *wp = luakit_w32_wide(path);
  if (!wp) {
    *error = errno == ENOMEM ? ENOMEM : ENOENT;
    return NULL;
  }
  DWORD attr = GetFileAttributesW(wp);
  if (attr == INVALID_FILE_ATTRIBUTES) {
    *error = w32_errno(GetLastError());
    free(wp);
    return NULL;
  }
  if (!(attr & FILE_ATTRIBUTE_DIRECTORY)) {
    *error = ENOTDIR;
    free(wp);
    return NULL;
  }
  size_t n = wcslen(wp);
  wchar_t *pattern = malloc((n + 3) * sizeof(wchar_t));
  luakit_dir_t *d = calloc(1, sizeof(*d));
  if (!pattern || !d) {
    free(wp);
    free(pattern);
    free(d);
    *error = ENOMEM;
    return NULL;
  }
  memcpy(pattern, wp, n * sizeof(wchar_t));
  if (n > 0 && pattern[n - 1] != L'\\' && pattern[n - 1] != L'/') {
    pattern[n++] = L'\\';
  }
  pattern[n++] = L'*';
  pattern[n] = 0;
  d->find = FindFirstFileW(pattern, &d->data);
  DWORD e = GetLastError();
  free(wp);
  free(pattern);
  if (d->find == INVALID_HANDLE_VALUE) {
    if (e == ERROR_FILE_NOT_FOUND) {
      d->pending = 0;
      return d;
    }
    free(d);
    *error = w32_errno(e);
    return NULL;
  }
  d->pending = 1;
  return d;
}

const char *luakit_internal_readdir(luakit_dir_t *d) {
  free(d->name);
  d->name = NULL;
  if (d->find == INVALID_HANDLE_VALUE) {
    return NULL;
  }
  if (!d->pending && !FindNextFileW(d->find, &d->data)) {
    return NULL;
  }
  d->pending = 0;
  d->name = luakit_w32_utf8(d->data.cFileName);
  return d->name ? d->name : ".";
}

void luakit_internal_closedir(luakit_dir_t *d) {
  if (d->find != INVALID_HANDLE_VALUE) {
    FindClose(d->find);
  }
  free(d->name);
  free(d);
}

int luakit_internal_stat(const char *path, luakit_file_info_t *out) {
  wchar_t *wp = luakit_w32_wide(path);
  WIN32_FILE_ATTRIBUTE_DATA a;
  int ok = wp && GetFileAttributesExW(wp, GetFileExInfoStandard, &a);
  free(wp);
  if (!ok) {
    return -1;
  }
  ULARGE_INTEGER t;
  t.LowPart = a.ftLastWriteTime.dwLowDateTime;
  t.HighPart = a.ftLastWriteTime.dwHighDateTime;
  out->is_file = !(a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
  out->mtime_sec = (long long)(t.QuadPart / 10000000ULL);
  out->mtime_nsec = (long long)(t.QuadPart % 10000000ULL) * 100;
  out->size = ((long long)a.nFileSizeHigh << 32) | a.nFileSizeLow;
  return 0;
}

#else

struct luakit_dir {
  DIR *dir;
};

FILE *luakit_internal_fopen(const char *path, const char *mode) {
  return fopen(path, mode);
}

luakit_dir_t *luakit_internal_opendir(const char *path, int *error) {
  luakit_dir_t *d = malloc(sizeof(*d));
  if (!d) {
    *error = ENOMEM;
    return NULL;
  }
  d->dir = opendir(path);
  if (!d->dir) {
    *error = errno;
    free(d);
    return NULL;
  }
  return d;
}

const char *luakit_internal_readdir(luakit_dir_t *d) {
  struct dirent *e = readdir(d->dir);
  return e ? e->d_name : NULL;
}

void luakit_internal_closedir(luakit_dir_t *d) {
  closedir(d->dir);
  free(d);
}

int luakit_internal_stat(const char *path, luakit_file_info_t *out) {
  struct stat st;
  if (stat(path, &st) != 0) {
    return -1;
  }
  out->is_file = S_ISREG(st.st_mode);
  out->mtime_sec = (long long)st.st_mtim.tv_sec;
  out->mtime_nsec = (long long)st.st_mtim.tv_nsec;
  out->size = (long long)st.st_size;
  return 0;
}

#endif
