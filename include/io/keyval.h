/* io/keyval.h -- read and write flat "key = value" text files */

#ifndef DPTLIB_KEYVAL_H
#define DPTLIB_KEYVAL_H

#include "base/result.h"

/**
 * \file
 *
 * A flat text file of settings, one "key = value" pair per line, such as
 * "mouse.swap_buttons = yes". Space around the key and the value is ignored.
 * A line whose first non-space character is '#' is a comment. A '#' later in
 * a line is part of the value, so a value can be a colour such as "#FF8000".
 * Blank lines are ignored.
 */

/** Longest line keyval_read accepts, newline included. */
#define keyval_MAXLINE 1024

/**
 * Called by keyval_read for each pair in file order.
 *
 * \param[in] key    The key, trimmed. Never empty.
 * \param[in] value  The value, trimmed. Can be empty.
 * \param[in] line   The pair's line number, counted from 1.
 * \param[in] opaque The caller's pointer.
 * \return \ref result_OK to go on. Any other result stops the read and
 *         keyval_read returns it.
 */
typedef result_t (keyval_fn)(const char *key,
                             const char *value,
                             int         line,
                             void       *opaque);

/**
 * Called by keyval_read for each line that is not a pair, a comment or
 * blank: one with no '=', an empty key, or one longer than \ref
 * keyval_MAXLINE.
 *
 * \param[in] line   The bad line's number, counted from 1.
 * \param[in] opaque The caller's pointer.
 */
typedef void (keyval_bad_fn)(int line, void *opaque);

/**
 * Reads the file 'path' and calls 'fn' for each pair in it.
 *
 * \param[in] path   The file to read.
 * \param[in] fn     Called for each pair.
 * \param[in] bad    Called for each bad line, or NULL to skip them quietly.
 * \param[in] opaque Passed to 'fn' and 'bad'.
 * \return \ref result_OK, \ref result_FILE_NOT_FOUND if 'path' cannot be
 *         opened, or the first result other than \ref result_OK that 'fn'
 *         returned.
 */
result_t keyval_read(const char    *path,
                     keyval_fn     *fn,
                     keyval_bad_fn *bad,
                     void          *opaque);

/** One pair for keyval_write. */
typedef struct keyval_pair
{
  const char *key;
  const char *value;
  const char *comment; /* written as "# comment" before the pair, or NULL */
}
keyval_pair_t;

/**
 * Writes 'npairs' pairs to the file 'path', replacing it. The pairs go to a
 * temporary file beside 'path' first, which then replaces 'path', so a
 * failed write leaves the old file intact.
 *
 * \param[in] path   The file to write.
 * \param[in] header Written as a "# header" first line, or NULL for none.
 * \param[in] pairs  The pairs, written in order.
 * \param[in] npairs The number of pairs. Zero writes a file that holds only
 *                   the header.
 * \return \ref result_OK, or \ref result_FOPEN_FAILED if the file cannot be
 *         written.
 */
result_t keyval_write(const char          *path,
                      const char          *header,
                      const keyval_pair_t *pairs,
                      int                  npairs);

#endif /* DPTLIB_KEYVAL_H */
