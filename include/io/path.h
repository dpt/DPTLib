/* io/path.h -- filename path handling */

#ifndef DPTLIB_PATH
#define DPTLIB_PATH

#include <stddef.h>

#define DPTLIB_MAXPATH 256 /* not ideal */

/* Prefix for scratch files written by tests: /tmp on POSIX, the current
 * directory elsewhere. */
#if defined(__riscos) || defined(_WIN32)
#define DPTLIB_TMPPREFIX ""
#else
#define DPTLIB_TMPPREFIX "/tmp/"
#endif

/**
 * Build a path from a printf-like format string, substituting `%s` from the
 * varargs exactly as printf would, then rewriting the result for the host
 * path convention: every literal '/' becomes the host directory separator,
 * and on RISC OS the final ".ext" suffix (the dotted extension after the
 * last '/'), if present, is dropped -- file type there is separate
 * filesystem metadata, never part of the pathname string.
 *
 * Only `%s` conversions are supported.
 *
 * Note: Returns a pointer to an internal static buffer of length
 * `DPTLIB_MAXPATH`.
 */
const char *pathf(const char *fmt, ...);

/**
 * Tests whether a directory leafname (as returned by dirscan_walk) has the
 * dotted extension 'ext', e.g. ".png", under the host convention. On a
 * match, writes the leaf with that extension stripped into 'name' (capacity
 * 'cap') and returns nonzero.
 *
 * On RISC OS a leafname carries no extension in the string at all -- file
 * type is separate filesystem metadata, not a suffix -- so every leaf
 * matches unchanged (a straight copy into 'name'), except one still holding
 * a foreign "/ext" suffix (e.g. "Bold/map"), which never matches.
 *
 * \return Nonzero on a match, zero if "leaf" lacks 'ext' or does not fit
 *         'cap'.
 */
int path_leaf_strip_ext(const char *leaf,
                        const char *ext,
                        char       *name,
                        size_t      cap);

/**
 * Tests whether 'leaf' is safe to use as a single directory entry name
 * supplied by another task (e.g. a drag-and-drop save's leafname): non-NULL,
 * non-empty, containing no host path separator ('/', plus '\\' on Windows,
 * '.' on RISC OS), and not "." or "..".
 *
 * Rejecting a leafname with a separator stops it reaching outside the
 * intended directory (e.g. "../x" or "a/b").
 *
 * \return Nonzero if 'leaf' is a valid single entry name, zero otherwise.
 */
int path_leaf_valid(const char *leaf);

/**
 * Returns the leafname of 'path': whatever follows its last host path
 * separator ('/', plus '\\' on Windows; '.' or ':' on RISC OS), or 'path'
 * itself if it has none.
 *
 * \return Pointer into 'path'.
 */
const char *path_leaf(const char *path);

/**
 * Tests whether 'path' is already a full (rooted) path under the host
 * convention, rather than a bare leafname or a relative path.
 *
 * Desktop: starts with '/' (also a drive letter, e.g. "C:\\", on Windows).
 * RISC OS: contains a filing system specifier ("<fs>::disc.$.") or starts
 * with '$' (the current directory's root, "$.").
 *
 * \return Nonzero if 'path' is a full path, zero if NULL, empty, or
 *         relative.
 */
int path_is_full(const char *path);

/**
 * Writes the directory holding 'path' into 'out' (capacity 'cap'): 'path' up
 * to its last host path separator ('/' on the desktop, '.' on RISC OS). On
 * the desktop the parent of "/a" is "/".
 *
 * \return Nonzero on success, zero if 'path' is the root, has no separator
 *         or its parent does not fit 'cap'.
 */
int path_parent(const char *path, char *out, size_t cap);

/**
 * Writes 'dir' and 'leaf' joined by the host path separator ('/' on the
 * desktop, '.' on RISC OS) into 'out' (capacity 'cap'). Unlike pathf, 'dir'
 * is already in host form and neither part is rewritten, so a leaf holding a
 * '.' (such as a directory listing's entry) is safe.
 *
 * \return Nonzero on success, zero if the path does not fit 'cap'.
 */
int path_join(const char *dir, const char *leaf, char *out, size_t cap);

/**
 * Tests whether anything (a file or a directory) is at 'path'.
 *
 * \return Nonzero if 'path' exists, zero if not.
 */
int path_exists(const char *path);

/**
 * Tests whether 'path' is a directory. On RISC OS an image file (such as an
 * archive) is not a directory.
 *
 * \return Nonzero if 'path' is a directory, zero if not or it is absent.
 */
int path_is_dir(const char *path);

/**
 * Writes the per-user data directory for application 'app' into 'out'
 * (capacity 'cap'), creating it and any missing parents. That is
 * `~/Library/Application Support/<app>` on macOS, `%APPDATA%\<app>` on
 * Windows and `<Choices$Write>.<app>` on RISC OS. Elsewhere it is
 * `$XDG_DATA_HOME/<app>`, or `~/.local/share/<app>` when that is unset, with
 * 'app' in lower case.
 *
 * \return Nonzero on success, zero if the base is unknown, the path does not
 *         fit 'cap' or the directory cannot be made.
 */
int path_user_data(const char *app, char *out, size_t cap);

/**
 * Writes the per-user configuration directory for application 'app' into
 * 'out' (capacity 'cap'), creating it and any missing parents. It is the
 * same as path_user_data except on XDG systems, where it is
 * `$XDG_CONFIG_HOME/<app>`, or `~/.config/<app>` when that is unset, with
 * 'app' in lower case.
 *
 * \return Nonzero on success, zero if the base is unknown, the path does not
 *         fit 'cap' or the directory cannot be made.
 */
int path_user_config(const char *app, char *out, size_t cap);

/**
 * Writes the path of scrap file 'leaf' for application 'app' into 'out'
 * (capacity 'cap'), creating the application's scrap directory: a place for
 * short-lived files, such as one handed between programs. That is
 * `<Wimp$ScrapDir>.<app>.<leaf>` on RISC OS and `%TEMP%\<app>\<leaf>` (or
 * `%TMP%`) on Windows. Elsewhere it is `$TMPDIR/<app>/<leaf>`, or
 * `/tmp/<app>/<leaf>` when that is unset. The file itself is not created.
 *
 * \return Nonzero on success, zero if the path does not fit 'cap' or the
 *         directory cannot be made.
 */
int path_scrap(const char *app, const char *leaf, char *out, size_t cap);

#endif /* DPTLIB_PATH */
