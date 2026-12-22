/* io/path/path.c */

#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#ifdef _WIN32
#include <direct.h>
#endif

#ifdef __riscos
#include "kernel.h"
#include "swis.h"
#endif

#include "base/utils.h"
#include "io/path.h"

const char *pathf(const char *fmt, ...)
{
  static char buf[DPTLIB_MAXPATH];

  va_list     args;

  assert(fmt);

  va_start(args, fmt);
  vsnprintf(buf, sizeof(buf), fmt, args);
  va_end(args);

#ifdef __riscos

  /* Strip a dotted extension from the final path component only -- RISC OS
   * has no extension in the string at all, so translating mid-path '/'
   * separators to '.' below would otherwise leave it looking like one more
   * directory level.
   *
   * No '/' at all means there is no Unix-style leaf to strip: the string may
   * already be a native path, where '.' is the directory separator, so it is
   * left alone. */
  {
    char *leaf;
    char *dot;
    char *p;

    leaf = strrchr(buf, '/');
    if (leaf != NULL)
    {
      dot = strrchr(leaf + 1, '.');
      if (dot != NULL)
        *dot = '\0';
    }

    for (p = buf; *p != '\0'; p++)
      if (*p == '/')
        *p = '.';
  }

#endif

  return buf;
}

int path_leaf_strip_ext(const char *leaf,
                        const char *ext,
                        char       *name,
                        size_t      cap)
{
  assert(leaf);
  assert(ext);
  assert(name);

#ifdef __riscos

  {
    size_t leaflen;

    /* No extension in the string to match against -- filetype is separate
     * metadata -- so every leaf matches, unchanged. A leaf still carrying a
     * "/ext" suffix is some other file kept under its foreign name (e.g. a
     * font's "/map" sidecar), so reject it. */
    NOT_USED(ext);

    if (strchr(leaf, '/') != NULL)
      return 0;

    leaflen = strlen(leaf);
    if (leaflen + 1 > cap)
      return 0;

    memcpy(name, leaf, leaflen + 1);

    return 1;
  }

#else

  {
    size_t leaflen;
    size_t extlen;

    leaflen = strlen(leaf);
    extlen  = strlen(ext);

    if (leaflen <= extlen || leaflen - extlen >= cap)
      return 0;
    if (strcmp(leaf + leaflen - extlen, ext) != 0)
      return 0;

    memcpy(name, leaf, leaflen - extlen);
    name[leaflen - extlen] = '\0';

    return 1;
  }

#endif
}

int path_leaf_valid(const char *leaf)
{
  if (leaf == NULL || leaf[0] == '\0')
    return 0;

  if (strcmp(leaf, ".") == 0 || strcmp(leaf, "..") == 0)
    return 0;

#ifdef __riscos
  if (strchr(leaf, '.') != NULL)
    return 0;
#else
  if (strchr(leaf, '/') != NULL)
    return 0;
#ifdef _WIN32
  if (strchr(leaf, '\\') != NULL)
    return 0;
#endif
#endif

  return 1;
}

const char *path_leaf(const char *path)
{
  const char *leaf;
  const char *p;

  assert(path);

  leaf = path;
  for (p = path; *p != '\0'; p++)
  {
#ifdef __riscos
    if (*p == '.' || *p == ':')
#elif defined(_WIN32)
    if (*p == '/' || *p == '\\')
#else
    if (*p == '/')
#endif
      leaf = p + 1;
  }

  return leaf;
}

int path_is_full(const char *path)
{
  if (path == NULL || path[0] == '\0')
    return 0;

#ifdef __riscos

  if (path[0] == '$')
    return 1;
  if (strstr(path, "::") != NULL)
    return 1;

  return 0;

#else

#ifdef _WIN32
  if (((path[0] >= 'A' && path[0] <= 'Z') ||
       (path[0] >= 'a' && path[0] <= 'z')) &&
      path[1] == ':' &&
      (path[2] == '\\' || path[2] == '/'))
    return 1;
#endif

  return path[0] == '/';

#endif
}

int path_parent(const char *path, char *out, size_t cap)
{
  const char *sep;
  size_t      len;

  assert(path);
  assert(out);

#ifdef __riscos
  /* "adfs::Disc.$.Dir" -> "adfs::Disc.$"; stop at the root or a bare name */
  sep = strrchr(path, '.');
  if (sep == NULL || sep == path)
    return 0;

  len = (size_t) (sep - path);
#else
  sep = strrchr(path, '/');
  if (sep == NULL || (sep == path && path[1] == '\0'))
    return 0;

  len = (size_t) (sep - path);
  if (len == 0)
    len = 1; /* the parent of "/a" is "/" */
#endif

  if (len >= cap)
    return 0;

  memcpy(out, path, len);
  out[len] = '\0';

  return 1;
}

int path_join(const char *dir, const char *leaf, char *out, size_t cap)
{
  int n;

  assert(dir);
  assert(leaf);
  assert(out);

#ifdef __riscos
  n = snprintf(out, cap, "%s.%s", dir, leaf);
#else
  n = snprintf(out, cap, "%s/%s", dir, leaf);
#endif

  return n >= 0 && (size_t) n < cap;
}

/* 0 if nothing is at 'path', 1 for a file, 2 for a directory. SharedCLibrary
 * has no stat() so RISC OS asks OS_File 17, where an image file counts as a
 * file. */
static int path_kind(const char *path)
{
#ifdef __riscos
  int type;

  if (_swix(OS_File, _INR(0,1) | _OUT(0), 17, path, &type) != NULL)
    return 0;

  return type == 2 ? 2 : type != 0;
#else
  struct stat st;

  if (stat(path, &st) != 0)
    return 0;

  return (st.st_mode & S_IFMT) == S_IFDIR ? 2 : 1;
#endif
}

int path_exists(const char *path)
{
  assert(path);

  return path_kind(path) != 0;
}

int path_is_dir(const char *path)
{
  assert(path);

  return path_kind(path) == 2;
}

/* make one directory, succeeding if it is already there */
static int path_mkdir(const char *path)
{
#if defined(__riscos)
  /* OS_File 8 leaves an existing directory alone */
  return _swix(OS_File, _INR(0,1) | _IN(4), 8, path, 0) == NULL;
#elif defined(_WIN32)
  return _mkdir(path) == 0 || errno == EEXIST;
#else
  return mkdir(path, 0755) == 0 || errno == EEXIST;
#endif
}

/* Shared by path_user_data and path_user_config, which differ only in the
 * XDG variable 'xdg' and its fallback 'fallback' under $HOME. */
static int path_user_dir(const char *app,
                         const char *xdg,
                         const char *fallback,
                         char       *out,
                         size_t      cap)
{
  const char *base;
  int         n;
#ifndef __riscos
  char *p;
  char  sep;
#endif

  assert(app);
  assert(out);

  NOT_USED(xdg);
  NOT_USED(fallback);

  n = -1;
#if defined(__riscos)
  base = getenv("Choices$Write");
  if (base != NULL)
    n = snprintf(out, cap, "%s.%s", base, app);
#elif defined(_WIN32)
  base = getenv("APPDATA");
  if (base != NULL)
    n = snprintf(out, cap, "%s\\%s", base, app);
#elif defined(__APPLE__)
  base = getenv("HOME");
  if (base != NULL)
    n = snprintf(out, cap, "%s/Library/Application Support/%s", base, app);
#else
  /* XDG names are lower case by convention */
  base = getenv(xdg);
  if (base != NULL && base[0] != '\0')
  {
    n = snprintf(out, cap, "%s/%s", base, app);
  }
  else
  {
    base = getenv("HOME");
    if (base != NULL)
      n = snprintf(out, cap, "%s/%s/%s", base, fallback, app);
  }
  if (n >= 0 && (size_t) n < cap)
    for (p = out + n - strlen(app); *p != '\0'; p++)
      *p = (char) tolower((unsigned char) *p);
#endif
  if (n < 0 || (size_t) n >= cap)
    return 0;

#ifndef __riscos
  /* make any missing parents first, as mkdir -p does; failures there show
   * up as a failure to make the leaf */
  for (p = out + 1; *p != '\0'; p++)
  {
#ifdef _WIN32
    if (*p != '\\' && *p != '/')
      continue;
#else
    if (*p != '/')
      continue;
#endif
    sep = *p;
    *p  = '\0';
    (void) path_mkdir(out);
    *p  = sep;
  }
#endif

  return path_mkdir(out) && path_is_dir(out);
}

int path_user_data(const char *app, char *out, size_t cap)
{
  return path_user_dir(app, "XDG_DATA_HOME", ".local/share", out, cap);
}

int path_user_config(const char *app, char *out, size_t cap)
{
  return path_user_dir(app, "XDG_CONFIG_HOME", ".config", out, cap);
}

int path_scrap(const char *app, const char *leaf, char *out, size_t cap)
{
#ifndef __riscos
  const char *base;
#endif
  char sep;
  int  n;
  int  m;

  assert(app);
  assert(leaf);
  assert(out);

#if defined(__riscos)
  sep = '.';
  n   = snprintf(out, cap, "<Wimp$ScrapDir>.%s", app);
#elif defined(_WIN32)
  base = getenv("TEMP");
  if (base == NULL || base[0] == '\0')
    base = getenv("TMP");
  if (base == NULL || base[0] == '\0')
    base = ".";
  sep = '\\';
  n   = snprintf(out, cap, "%s\\%s", base, app);
#else
  base = getenv("TMPDIR");
  if (base == NULL || base[0] == '\0')
    base = "/tmp";
  sep = '/';
  n   = snprintf(out, cap, "%s%s%s", base,
                 base[strlen(base) - 1] == '/' ? "" : "/", app);
#endif
  if (n < 0 || (size_t) n >= cap || !path_mkdir(out))
    return 0;

  m = snprintf(out + n, cap - (size_t) n, "%c%s", sep, leaf);
  return m >= 0 && (size_t) m < cap - (size_t) n;
}
