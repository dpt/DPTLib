/* io/fileops.h -- whole-object file operations: copy, delete, count */

#ifndef DPTLIB_FILEOPS_H
#define DPTLIB_FILEOPS_H

#include <stddef.h>

#include "base/result.h"

/**
 * \file fileops.h
 *
 * File operations of the kind a filer offers: each one acts on a file or on
 * a whole directory tree. Paths use the host separator. When a call fails,
 * errno holds the cause where the host sets one, for strerror.
 *
 * Off RISC OS the walk skips subdirectories whose leafname starts with '.',
 * as io/dirscan does. A directory that holds one cannot be deleted.
 */

/** Flags for fileops_copy. */
enum
{
  fileops_FORCE = 1 << 0, /**< replace an existing destination */
  fileops_NEWER = 1 << 1  /**< with fileops_FORCE, replace only an older
                           *   destination file */
};

/** Totals filled in by fileops_count. */
typedef struct fileops_count
{
  long long files; /**< plain files */
  long long dirs;  /**< directories, the top one included */
  long long bytes; /**< total length of the files */
}
fileops_count_t;

/** Access bits for fileops_get_access and fileops_set_access, as RISC OS
 *  attributes. Off RISC OS, owner maps to the user bits and public to the
 *  group and other bits. Locked exists only on RISC OS. */
enum
{
  fileops_OWNER_READ   = 1 << 0,
  fileops_OWNER_WRITE  = 1 << 1,
  fileops_LOCKED       = 1 << 3,
  fileops_PUBLIC_READ  = 1 << 4,
  fileops_PUBLIC_WRITE = 1 << 5
};

/**
 * Make one directory.
 *
 * \return \ref result_OK, \ref result_EXISTS if something is already at
 *         'path', or \ref result_BAD_ARG if the directory could not be made.
 */
result_t fileops_mkdir(const char *path);

/**
 * Copy a file, or a directory and everything in it, to 'dst'.
 *
 * \param[in] src   Existing file or directory.
 * \param[in] dst   Destination path; its parent must exist.
 * \param[in] flags fileops_FORCE and fileops_NEWER, or 0.
 * \return \ref result_OK, \ref result_EXISTS if 'dst' exists and
 *         fileops_FORCE is clear, \ref result_FILE_NOT_FOUND if 'src' is
 *         missing, \ref result_BAD_ARG if 'dst' lies inside 'src', or \ref
 *         result_FOPEN_FAILED if a file could not be read or written.
 */
result_t fileops_copy(const char *src, const char *dst, unsigned int flags);

/**
 * Delete a file, or a directory and everything in it.
 *
 * \return \ref result_OK, \ref result_FILE_NOT_FOUND if 'path' is missing,
 *         or \ref result_BAD_ARG if something could not be deleted.
 */
result_t fileops_delete(const char *path);

/**
 * Count the files and directories under 'path', and their size. A file
 * counts as one file.
 *
 * \param[in]  path  File or directory.
 * \param[out] count Receives the totals.
 * \return \ref result_OK or \ref result_FILE_NOT_FOUND.
 */
result_t fileops_count(const char *path, fileops_count_t *count);

/**
 * Set the modification time of a file, or of a directory and everything in
 * it, to now.
 *
 * \return \ref result_OK, or \ref result_BAD_ARG if an object could not be
 *         stamped.
 */
result_t fileops_stamp(const char *path);

/**
 * Read the access bits of 'path'.
 *
 * \param[in]  path   File or directory.
 * \param[out] access Receives fileops_OWNER_READ and the rest.
 * \return \ref result_OK or \ref result_FILE_NOT_FOUND.
 */
result_t fileops_get_access(const char *path, unsigned int *access);

/**
 * Set the access bits of 'path'.
 *
 * \return \ref result_OK or \ref result_BAD_ARG.
 */
result_t fileops_set_access(const char *path, unsigned int access);

/**
 * Tests whether 'leaf' matches 'pattern', ignoring case. In the pattern '*'
 * matches any run of characters and '#' matches one, as on RISC OS.
 *
 * \return Nonzero on a match.
 */
int fileops_match(const char *pattern, const char *leaf);

/**
 * Search 'dir' and everything below it, depth first, for an object whose
 * leafname matches 'pattern' (see fileops_match).
 *
 * \param[in]  dir     Directory to search.
 * \param[in]  pattern Pattern to match.
 * \param[out] found   Receives the full path of the first match.
 * \param[in]  cap     Capacity of 'found'.
 * \return \ref result_OK, \ref result_NOT_FOUND if nothing matched, or \ref
 *         result_FILE_NOT_FOUND if 'dir' could not be read.
 */
result_t fileops_find(const char *dir,
                      const char *pattern,
                      char       *found,
                      size_t      cap);

/**
 * Read the whole of a file into a new block, with a NUL after the last byte.
 * The NUL is not part of the length, and the file can hold others.
 *
 * \param[in]  path File to read.
 * \param[in]  max  Most bytes to accept, or 0 for no limit.
 * \param[out] data Receives the block, for the caller to free. An empty file
 *                  gives a block too. Set only on success.
 * \param[out] len  Receives the length in bytes, or NULL. Set only on
 *                  success.
 * \return \ref result_OK, \ref result_FILE_NOT_FOUND if 'path' could not be
 *         opened, \ref result_TOO_BIG if it holds more than 'max' bytes,
 *         \ref result_FOPEN_FAILED if it could not be read, or \ref
 *         result_OOM.
 */
result_t fileops_load(const char *path,
                      size_t      max,
                      void      **data,
                      size_t     *len);

/**
 * Rename the file 'tmp' to 'path', replacing any file there. To save a file
 * safely, write all of it to a temporary name beside 'path', then call this.
 *
 * If this fails then 'tmp' is deleted, unless the old 'path' had to go first
 * to make room, when 'tmp' is the only copy left and stays.
 *
 * \param[in] tmp  The new file, on the same filing system as 'path'.
 * \param[in] path The file to replace. It need not exist.
 * \return \ref result_OK or \ref result_FOPEN_FAILED.
 */
result_t fileops_replace(const char *tmp, const char *path);

#endif /* DPTLIB_FILEOPS_H */
