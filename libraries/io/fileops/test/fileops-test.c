/* io/fileops/test/fileops-test.c */

#include <stdio.h>
#include <string.h>

#include "base/utils.h"
#include "io/fileops.h"
#include "io/path.h"

#include "test/all-tests.h"
#include "test/tmpdir.h"

/* the tree tests need a POSIX scratch directory, as dirlist-test's */
#if !defined(_WIN32) && !defined(__riscos)
#define FILEOPS_TEST_HAS_FS 1
#endif

static result_t test_match(void)
{
  if (!fileops_match("*.txt", "Notes.TXT") ||
      !fileops_match("a#c", "abc") ||
      !fileops_match("*", "") ||
      fileops_match("a#c", "ac") ||
      fileops_match("*.txt", "notes.png") ||
      !fileops_match("a*b*c", "aXbYbZc"))
    return result_TEST_FAILED;

  return result_TEST_PASSED;
}

#ifdef FILEOPS_TEST_HAS_FS

#include <stdlib.h>
#include <unistd.h>

static int write_file(const char *path, const char *text)
{
  FILE *fp;

  fp = fopen(path, "wb");
  if (fp == NULL)
    return 0;
  fputs(text, fp);
  fclose(fp);

  return 1;
}

/* build root/{a.txt "abc", sub/{b "hello", .hidden "x"}}, copy root to
 * root2, then count, find, stamp, set access and delete both */
static result_t test_tree(void)
{
  result_t        rc;
  char            root[256];
  char            root2[256];
  char            path[512];
  char            found[512];
  fileops_count_t count;
  unsigned int    access;

  rc = result_TEST_FAILED;

  if (snprintf(root, sizeof(root), "%s/dptlib-fileops-XXXXXX",
               test_tmpdir()) >= (int) sizeof(root) || mkdtemp(root) == NULL)
    return result_TEST_FAILED;
  snprintf(root2, sizeof(root2), "%s-copy", root);

  snprintf(path, sizeof(path), "%s/a.txt", root);
  if (!write_file(path, "abc"))
    goto cleanup;
  snprintf(path, sizeof(path), "%s/sub", root);
  if (fileops_mkdir(path) != result_OK)
    goto cleanup;
  if (fileops_mkdir(path) != result_EXISTS)
    goto cleanup;
  snprintf(path, sizeof(path), "%s/sub/b", root);
  if (!write_file(path, "hello"))
    goto cleanup;
  snprintf(path, sizeof(path), "%s/sub/.hidden", root);
  if (!write_file(path, "x"))
    goto cleanup;

  if (fileops_count(root, &count) != result_OK || count.files != 3 ||
      count.dirs != 2 || count.bytes != 9)
    goto cleanup;

  snprintf(path, sizeof(path), "%s/sub/copy", root);
  if (fileops_copy(root, path, 0) != result_BAD_ARG) /* into itself */
    goto cleanup;

  if (fileops_copy(root, root2, 0) != result_OK)
    goto cleanup;
  if (fileops_copy(root, root2, 0) != result_EXISTS)
    goto cleanup;
  if (fileops_copy(root, root2, fileops_FORCE) != result_OK)
    goto cleanup;
  if (fileops_count(root2, &count) != result_OK || count.files != 3 ||
      count.bytes != 9)
    goto cleanup;

  if (fileops_find(root2, "B", found, sizeof(found)) != result_OK ||
      strcmp(path_leaf(found), "b") != 0)
    goto cleanup;
  if (fileops_find(root2, "nothing*", found, sizeof(found)) !=
      result_NOT_FOUND)
    goto cleanup;

  if (fileops_stamp(root2) != result_OK)
    goto cleanup;

  snprintf(path, sizeof(path), "%s/a.txt", root2);
  if (fileops_set_access(path, fileops_OWNER_READ) != result_OK ||
      fileops_get_access(path, &access) != result_OK ||
      access != fileops_OWNER_READ)
    goto cleanup;

  if (fileops_delete(root2) != result_OK || path_exists(root2))
    goto cleanup;

  rc = result_TEST_PASSED;

cleanup:
  (void) fileops_delete(root2);
  (void) fileops_delete(root);

  if (path_exists(root))
    rc = result_TEST_FAILED;

  return rc;
}

/* does the file at path hold exactly text? */
static int holds(const char *path, const char *text)
{
  void  *data;
  size_t len;
  int    same;

  if (fileops_load(path, 0, &data, &len) != result_OK)
    return 0;

  /* the comparison takes in the NUL that fileops_load adds */
  same = len == strlen(text) && memcmp(data, text, len + 1) == 0;
  free(data);

  return same;
}

static result_t test_load_replace(void)
{
  result_t rc;
  char     root[256];
  char     path[512];
  char     tmp[512];
  char     dir[512];
  void    *data;
  size_t   len;

  rc = result_TEST_FAILED;

  if (snprintf(root, sizeof(root), "%s/dptlib-fileops-XXXXXX",
               test_tmpdir()) >= (int) sizeof(root) || mkdtemp(root) == NULL)
    return result_TEST_FAILED;
  snprintf(path, sizeof(path), "%s/file", root);
  snprintf(tmp, sizeof(tmp), "%s/file~", root);
  snprintf(dir, sizeof(dir), "%s/dir", root);

  data = NULL;
  len  = 99;
  if (fileops_load(path, 0, &data, &len) != result_FILE_NOT_FOUND)
    goto cleanup;
  if (!write_file(path, "") || !holds(path, ""))
    goto cleanup;
  if (!write_file(path, "hello") || !holds(path, "hello"))
    goto cleanup;
  if (fileops_load(path, 4, &data, &len) != result_TOO_BIG)
    goto cleanup;
  if (data != NULL || len != 99)
    goto cleanup;
  if (fileops_load(path, 5, &data, NULL) != result_OK)
    goto cleanup;
  free(data);

  /* over a file, then to a new name */
  if (!write_file(tmp, "new") || fileops_replace(tmp, path) != result_OK ||
      !holds(path, "new") || path_exists(tmp))
    goto cleanup;
  if (fileops_replace(path, tmp) != result_OK || !holds(tmp, "new") ||
      path_exists(path))
    goto cleanup;

  /* a missing file leaves the old one, and a directory is not replaced */
  if (!write_file(path, "old") || fileops_mkdir(dir) != result_OK)
    goto cleanup;
  if (fileops_replace(tmp, dir) != result_FOPEN_FAILED || !path_is_dir(dir) ||
      path_exists(tmp))
    goto cleanup;
  if (fileops_replace(tmp, path) != result_FOPEN_FAILED || !holds(path, "old"))
    goto cleanup;

  rc = result_TEST_PASSED;

cleanup:
  (void) fileops_delete(root);

  return rc;
}

#endif /* FILEOPS_TEST_HAS_FS */

result_t fileops_test(const char *resources)
{
  static result_t (*const tests[])(void) =
  {
    test_match,
#ifdef FILEOPS_TEST_HAS_FS
    test_tree,
    test_load_replace
#endif
  };

  size_t i;
  int    nfailures;

  NOT_USED(resources);

  nfailures = 0;
  for (i = 0; i < NELEMS(tests); i++)
    if (tests[i]() != result_TEST_PASSED)
      nfailures++;

  return (nfailures == 0) ? result_TEST_PASSED : result_TEST_FAILED;
}
