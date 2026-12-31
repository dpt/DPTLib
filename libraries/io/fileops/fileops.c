/* io/fileops/fileops.c -- whole-object file operations: copy, delete, count */

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __riscos
#include "kernel.h"
#include "swis.h"
#else
#include <sys/stat.h>
#include <sys/types.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <sys/utime.h>
#else
#include <utime.h>
#endif
#endif

#include "base/result.h"
#include "base/utils.h"
#include "utils/array.h"

#include "io/dirscan.h"
#include "io/path.h"

#include "io/fileops.h"

/* ----------------------------------------------------------------------- */

#ifdef __riscos
#define FILEOPS_SEP '.'
#else
#define FILEOPS_SEP '/'
#endif

/* "dir<sep>leaf". Returns zero if it does not fit. */
static int fileops_join(char       *out,
                        size_t      cap,
                        const char *dir,
                        const char *leaf)
{
  int n;

  n = snprintf(out, cap, "%s%c%s", dir, FILEOPS_SEP, leaf);

  return n >= 0 && (size_t) n < cap;
}

/* ----------------------------------------------------------------------- */

/* A directory's children: its files and its subdirectories. */
typedef struct fileops_kids
{
  const char *dir;
  char      **leaves;
  int         count;
  int         cap;
}
fileops_kids_t;

static result_t fileops_kids_add(fileops_kids_t *kids, const char *leaf)
{
  char *copy;

  if (array_grow((void **) &kids->leaves, sizeof(*kids->leaves), kids->count,
                 &kids->cap, 1, 8))
    return result_OOM;

  copy = strdup(leaf);
  if (copy == NULL)
    return result_OOM;

  kids->leaves[kids->count++] = copy;

  return result_OK;
}

/* dirscan_walk reports directories on some hosts too: keep only files */
static result_t fileops_kids_file(const char *leaf, void *opaque)
{
  fileops_kids_t *kids;
  char            path[DPTLIB_MAXPATH];

  kids = opaque;

  if (strcmp(leaf, ".") == 0 || strcmp(leaf, "..") == 0)
    return result_OK;

  if (!fileops_join(path, sizeof(path), kids->dir, leaf) || path_is_dir(path))
    return result_OK;

  return fileops_kids_add(kids, leaf);
}

static result_t fileops_kids_dir(const char *leaf, void *opaque)
{
  return fileops_kids_add(opaque, leaf);
}

static void fileops_kids_free(fileops_kids_t *kids)
{
  int i;

  for (i = 0; i < kids->count; i++)
    free(kids->leaves[i]);
  free(kids->leaves);
}

static result_t fileops_kids_scan(fileops_kids_t *kids, const char *dir)
{
  result_t rc;

  memset(kids, 0, sizeof(*kids));
  kids->dir = dir;

  rc = dirscan_walk(dir, fileops_kids_file, kids);
  if (rc == result_OK)
    rc = dirscan_walk_dirs(dir, fileops_kids_dir, kids);
  if (rc != result_OK)
    fileops_kids_free(kids);

  return rc;
}

/* Called for each object under a tree, the tree's root included: before its
 * children with post zero, and for a directory again after them with post
 * set. */
typedef result_t (fileops_visit_fn)(const char *path,
                                    int         is_dir,
                                    int         post,
                                    void       *opaque);

static result_t fileops_walk(const char       *path,
                             fileops_visit_fn *fn,
                             void             *opaque)
{
  result_t       rc;
  int            is_dir;
  fileops_kids_t kids;
  char           child[DPTLIB_MAXPATH];
  int            i;

  if (!path_exists(path))
    return result_FILE_NOT_FOUND;

  is_dir = path_is_dir(path);

  rc = fn(path, is_dir, 0, opaque);
  if (rc != result_OK || !is_dir)
    return rc;

  rc = fileops_kids_scan(&kids, path);
  if (rc != result_OK)
    return rc;

  for (i = 0; rc == result_OK && i < kids.count; i++)
  {
    if (!fileops_join(child, sizeof(child), path, kids.leaves[i]))
      rc = result_BUFFER_OVERFLOW;
    else
      rc = fileops_walk(child, fn, opaque);
  }

  fileops_kids_free(&kids);

  if (rc != result_OK)
    return rc;

  return fn(path, is_dir, 1, opaque);
}

/* ----------------------------------------------------------------------- */

/* Per-object primitives. */

#ifdef __riscos

static long long fileops_size(const char *path)
{
  int type;
  int size;

  if (_swix(OS_File, _INR(0,1) | _OUT(0) | _OUT(4), 17, path, &type,
            &size) != NULL || type != 1)
    return 0;

  return size;
}

/* the 5-byte stamp of a stamped object, or 0 */
static unsigned long long fileops_mtime(const char *path)
{
  unsigned int load;
  unsigned int exec;

  if (_swix(OS_File, _INR(0,1) | _OUTR(2,3), 17, path, &load,
            &exec) != NULL || (load & 0xFFF00000u) != 0xFFF00000u)
    return 0;

  return ((unsigned long long) (load & 0xFFu) << 32) | exec;
}

static int fileops_make_dir(const char *path)
{
  return _swix(OS_File, _INR(0,1) | _IN(4), 8, path, 0) == NULL;
}

static int fileops_remove(const char *path, int is_dir)
{
  NOT_USED(is_dir);

  /* OS_File 6 deletes a file or an empty directory */
  return _swix(OS_File, _INR(0,1), 6, path) == NULL;
}

static int fileops_touch(const char *path)
{
  /* OS_File 9: stamp with the current time */
  return _swix(OS_File, _INR(0,1), 9, path) == NULL;
}

/* OS_FSControl 26 keeps the filetype, which a byte copy would lose */
static int fileops_copy_file(const char *src, const char *dst)
{
  return _swix(OS_FSControl, _INR(0,3), 26, src, dst, 0) == NULL;
}

#else

static long long fileops_size(const char *path)
{
  struct stat st;

  if (stat(path, &st) != 0)
    return 0;

  return (long long) st.st_size;
}

static unsigned long long fileops_mtime(const char *path)
{
  struct stat st;

  if (stat(path, &st) != 0)
    return 0;

  return (unsigned long long) st.st_mtime;
}

static int fileops_make_dir(const char *path)
{
#ifdef _WIN32
  return _mkdir(path) == 0;
#else
  return mkdir(path, 0777) == 0;
#endif
}

static int fileops_remove(const char *path, int is_dir)
{
#ifdef _WIN32
  if (is_dir)
    return _rmdir(path) == 0;
#else
  NOT_USED(is_dir);
#endif

  return remove(path) == 0;
}

static int fileops_touch(const char *path)
{
#ifdef _WIN32
  return _utime(path, NULL) == 0;
#else
  return utime(path, NULL) == 0;
#endif
}

static int fileops_copy_file(const char *src, const char *dst)
{
  FILE  *in;
  FILE  *out;
  char   buf[8192];
  size_t n;
  int    ok;

  in = fopen(src, "rb");
  if (in == NULL)
    return 0;

  out = fopen(dst, "wb");
  if (out == NULL)
  {
    fclose(in);
    return 0;
  }

  ok = 1;
  while (ok && (n = fread(buf, 1, sizeof(buf), in)) > 0)
    ok = fwrite(buf, 1, n, out) == n;
  if (ferror(in))
    ok = 0;

  fclose(in);
  if (fclose(out) != 0)
    ok = 0;

  return ok;
}

#endif

/* ----------------------------------------------------------------------- */

result_t fileops_mkdir(const char *path)
{
  if (path == NULL)
    return result_NULL_ARG;

  if (path_exists(path))
    return result_EXISTS;

  return fileops_make_dir(path) ? result_OK : result_BAD_ARG;
}

/* ----------------------------------------------------------------------- */

typedef struct fileops_copy_state
{
  size_t       srclen;
  const char  *dst;
  unsigned int flags;
}
fileops_copy_state_t;

static result_t fileops_copy_visit(const char *path,
                                   int         is_dir,
                                   int         post,
                                   void       *opaque)
{
  fileops_copy_state_t *st;
  char                  to[DPTLIB_MAXPATH];
  int                   n;

  st = opaque;

  if (post)
    return result_OK;

  /* the source path below the tree's root, appended to the destination */
  n = snprintf(to, sizeof(to), "%s%s", st->dst, path + st->srclen);
  if (n < 0 || (size_t) n >= sizeof(to))
    return result_BUFFER_OVERFLOW;

  if (is_dir)
  {
    if (path_is_dir(to))
      return (st->flags & fileops_FORCE) ? result_OK : result_EXISTS;
    return fileops_make_dir(to) ? result_OK : result_FOPEN_FAILED;
  }

  if (path_exists(to))
  {
    if ((st->flags & fileops_FORCE) == 0)
      return result_EXISTS;
    if ((st->flags & fileops_NEWER) && fileops_mtime(to) >= fileops_mtime(path))
      return result_OK;
  }

  return fileops_copy_file(path, to) ? result_OK : result_FOPEN_FAILED;
}

result_t fileops_copy(const char *src, const char *dst, unsigned int flags)
{
  fileops_copy_state_t st;
  size_t               len;

  if (src == NULL || dst == NULL)
    return result_NULL_ARG;

  /* a tree copied into itself would never end */
  len = strlen(src);
  if (strncmp(dst, src, len) == 0 &&
      (dst[len] == '\0' || dst[len] == FILEOPS_SEP))
    return result_BAD_ARG;

  st.srclen = len;
  st.dst    = dst;
  st.flags  = flags;

  return fileops_walk(src, fileops_copy_visit, &st);
}

/* ----------------------------------------------------------------------- */

static result_t fileops_delete_visit(const char *path,
                                     int         is_dir,
                                     int         post,
                                     void       *opaque)
{
  NOT_USED(opaque);

  /* a directory goes once it is empty */
  if (is_dir && !post)
    return result_OK;

  return fileops_remove(path, is_dir) ? result_OK : result_BAD_ARG;
}

result_t fileops_delete(const char *path)
{
  if (path == NULL)
    return result_NULL_ARG;

  return fileops_walk(path, fileops_delete_visit, NULL);
}

/* ----------------------------------------------------------------------- */

static result_t fileops_count_visit(const char *path,
                                    int         is_dir,
                                    int         post,
                                    void       *opaque)
{
  fileops_count_t *count;

  count = opaque;

  if (post)
    return result_OK;

  if (is_dir)
  {
    count->dirs++;
  }
  else
  {
    count->files++;
    count->bytes += fileops_size(path);
  }

  return result_OK;
}

result_t fileops_count(const char *path, fileops_count_t *count)
{
  if (path == NULL || count == NULL)
    return result_NULL_ARG;

  memset(count, 0, sizeof(*count));

  return fileops_walk(path, fileops_count_visit, count);
}

/* ----------------------------------------------------------------------- */

static result_t fileops_stamp_visit(const char *path,
                                    int         is_dir,
                                    int         post,
                                    void       *opaque)
{
  NOT_USED(opaque);

  /* a directory last, as stamping its children changes its time again */
  if (is_dir && !post)
    return result_OK;

  return fileops_touch(path) ? result_OK : result_BAD_ARG;
}

result_t fileops_stamp(const char *path)
{
  if (path == NULL)
    return result_NULL_ARG;

  return fileops_walk(path, fileops_stamp_visit, NULL);
}

/* ----------------------------------------------------------------------- */

#ifdef __riscos

result_t fileops_get_access(const char *path, unsigned int *access)
{
  int type;
  int attr;

  if (path == NULL || access == NULL)
    return result_NULL_ARG;

  if (_swix(OS_File, _INR(0,1) | _OUT(0) | _OUT(5), 17, path, &type,
            &attr) != NULL || type == 0)
    return result_FILE_NOT_FOUND;

  *access = (unsigned int) attr & 0xFFu;

  return result_OK;
}

result_t fileops_set_access(const char *path, unsigned int access)
{
  if (path == NULL)
    return result_NULL_ARG;

  /* OS_File 4: write attributes */
  if (_swix(OS_File, _INR(0,1) | _IN(5), 4, path, access & 0xFFu) != NULL)
    return result_BAD_ARG;

  return result_OK;
}

#else

result_t fileops_get_access(const char *path, unsigned int *access)
{
  struct stat  st;
  unsigned int a;

  if (path == NULL || access == NULL)
    return result_NULL_ARG;

  if (stat(path, &st) != 0)
    return result_FILE_NOT_FOUND;

  a = 0;
#ifdef _WIN32
  if (st.st_mode & _S_IREAD)
    a |= fileops_OWNER_READ | fileops_PUBLIC_READ;
  if (st.st_mode & _S_IWRITE)
    a |= fileops_OWNER_WRITE | fileops_PUBLIC_WRITE;
#else
  if (st.st_mode & S_IRUSR)
    a |= fileops_OWNER_READ;
  if (st.st_mode & S_IWUSR)
    a |= fileops_OWNER_WRITE;
  if (st.st_mode & S_IROTH)
    a |= fileops_PUBLIC_READ;
  if (st.st_mode & S_IWOTH)
    a |= fileops_PUBLIC_WRITE;
#endif

  *access = a;

  return result_OK;
}

result_t fileops_set_access(const char *path, unsigned int access)
{
#ifdef _WIN32
  int mode;

  if (path == NULL)
    return result_NULL_ARG;

  /* Windows has one read-only bit for everyone */
  mode = _S_IREAD;
  if (access & fileops_OWNER_WRITE)
    mode |= _S_IWRITE;

  return _chmod(path, mode) == 0 ? result_OK : result_BAD_ARG;
#else
  struct stat st;
  mode_t      mode;

  if (path == NULL)
    return result_NULL_ARG;

  if (stat(path, &st) != 0)
    return result_FILE_NOT_FOUND;

  /* keep the execute and special bits */
  mode = st.st_mode & ~(mode_t) (S_IRUSR | S_IWUSR | S_IRGRP | S_IWGRP |
                                 S_IROTH | S_IWOTH);
  if (access & fileops_OWNER_READ)
    mode |= S_IRUSR;
  if (access & fileops_OWNER_WRITE)
    mode |= S_IWUSR;
  if (access & fileops_PUBLIC_READ)
    mode |= S_IRGRP | S_IROTH;
  if (access & fileops_PUBLIC_WRITE)
    mode |= S_IWGRP | S_IWOTH;

  return chmod(path, mode & 07777) == 0 ? result_OK : result_BAD_ARG;
#endif
}

#endif

/* ----------------------------------------------------------------------- */

int fileops_match(const char *pattern, const char *leaf)
{
  for (; *pattern != '\0'; pattern++, leaf++)
  {
    if (*pattern == '*')
    {
      /* try every split; patterns are short */
      for (;; leaf++)
      {
        if (fileops_match(pattern + 1, leaf))
          return 1;
        if (*leaf == '\0')
          return 0;
      }
    }

    if (*leaf == '\0')
      return 0;

    if (*pattern != '#' &&
        tolower((unsigned char) *pattern) != tolower((unsigned char) *leaf))
      return 0;
  }

  return *leaf == '\0';
}

typedef struct fileops_find_state
{
  const char *root;
  const char *pattern;
  char       *found;
  size_t      cap;
}
fileops_find_state_t;

static result_t fileops_find_visit(const char *path,
                                   int         is_dir,
                                   int         post,
                                   void       *opaque)
{
  fileops_find_state_t *st;
  int                   n;

  NOT_USED(is_dir);

  st = opaque;

  /* the directory searched is not a match for itself */
  if (post || strcmp(path, st->root) == 0 ||
      !fileops_match(st->pattern, path_leaf(path)))
    return result_OK;

  n = snprintf(st->found, st->cap, "%s", path);
  if (n < 0 || (size_t) n >= st->cap)
    return result_BUFFER_OVERFLOW;

  return result_STOP_WALK;
}

result_t fileops_find(const char *dir,
                      const char *pattern,
                      char       *found,
                      size_t      cap)
{
  result_t             rc;
  fileops_find_state_t st;

  if (dir == NULL || pattern == NULL || found == NULL || cap == 0)
    return result_NULL_ARG;

  st.root    = dir;
  st.pattern = pattern;
  st.found   = found;
  st.cap     = cap;

  rc = fileops_walk(dir, fileops_find_visit, &st);
  if (rc == result_STOP_WALK)
    return result_OK;
  if (rc == result_OK)
    return result_NOT_FOUND;

  return rc;
}

/* ----------------------------------------------------------------------- */

result_t fileops_load(const char *path, size_t max, void **data, size_t *len)
{
  result_t rc;
  FILE    *f;
  long     size;
  char    *block;

  if (path == NULL || data == NULL)
    return result_NULL_ARG;

  f = fopen(path, "rb");
  if (f == NULL)
    return result_FILE_NOT_FOUND;

  block = NULL;

  /* a directory can open, but gives no sensible size or fails to read */
  if (fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < 0 || size == LONG_MAX ||
      fseek(f, 0, SEEK_SET) != 0)
  {
    rc = result_FOPEN_FAILED;
    goto failure;
  }
  if (max > 0 && (size_t) size > max)
  {
    rc = result_TOO_BIG;
    goto failure;
  }

  block = malloc((size_t) size + 1);
  if (block == NULL)
  {
    rc = result_OOM;
    goto failure;
  }
  if (fread(block, 1, (size_t) size, f) != (size_t) size)
  {
    rc = result_FOPEN_FAILED;
    goto failure;
  }
  block[size] = '\0';
  fclose(f);

  *data = block;
  if (len)
    *len = (size_t) size;

  return result_OK;

failure:
  free(block);
  fclose(f);

  return rc;
}

/* ----------------------------------------------------------------------- */

result_t fileops_replace(const char *tmp, const char *path)
{
  int err;

  if (tmp == NULL || path == NULL)
    return result_NULL_ARG;

  if (rename(tmp, path) == 0)
    return result_OK;

  err = errno;

#if defined(_WIN32) || defined(__riscos)
  /* rename does not replace a file here, so the old one goes first: but not
   * for a new file that is missing, and never a directory */
  if (path_exists(tmp) && path_exists(path) && !path_is_dir(path) &&
      remove(path) == 0)
    return rename(tmp, path) == 0 ? result_OK : result_FOPEN_FAILED;
#endif

  (void) remove(tmp);
  errno = err;

  return result_FOPEN_FAILED;
}
