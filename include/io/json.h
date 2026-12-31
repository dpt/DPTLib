/* io/json.h -- JSON reader */

#ifndef DPTLIB_JSON_H
#define DPTLIB_JSON_H

#include <stddef.h>

#include "base/result.h"

/**
 * \file json.h
 *
 * Reads JSON text into an array of values, each with the index of its first
 * child and of its next sibling. The root is value 0. Walk an array or an
 * object like this:
 *
 *     for (i = j.values[parent].child; i != json_NONE; i = j.values[i].next)
 *
 * The reader is strict: it takes no comments, trailing commas or byte order
 * mark, and turns away the escape "\u0000". It does not check that strings
 * are valid UTF-8. Numbers go through strtod, so the C locale's decimal
 * point must be '.'.
 */

/** "No such value". */
#define json_NONE (-1)

/** How deep values can nest below the root. */
#define json_MAX_DEPTH 16

typedef enum json_type
{
  json_NULL,
  json_FALSE,
  json_TRUE,
  json_NUMBER,
  json_STRING,
  json_ARRAY,
  json_OBJECT
}
json_type_t;

typedef struct json_value
{
  json_type_t type;
  const char *name;   /**< an object member's name, else NULL */
  const char *string; /**< a json_STRING's text, else NULL */
  double      number; /**< a json_NUMBER's value, else 0 */
  int         child;  /**< first value in an array or object, or json_NONE */
  int         next;   /**< next sibling, or json_NONE */
}
json_value_t;

typedef struct json
{
  json_value_t *values;
  int           nvalues;
  int           allocated;
}
json_t;

/**
 * Parse JSON text. This decodes strings where they lie, so it changes
 * 'text', which must stay until the caller has finished with the values.
 *
 * \param[out] j    Receives the values. Free them with json_free. On failure
 *                  it is left empty, with nothing to free.
 * \param[in]  text The text, with a NUL at text[len], as fileops_load makes.
 * \param[in]  len  Length of the text in bytes, less the NUL.
 * \return \ref result_OK, \ref result_PARSE_ERROR or \ref result_OOM.
 */
result_t json_parse(json_t *j, char *text, size_t len);

/** Free the values, but not the text that they came from. */
void json_free(json_t *j);

/**
 * Find a member of an object. If names repeat then the first one counts.
 *
 * \return The member's index, or json_NONE if there is none, 'object' is not
 *         an object or 'object' is json_NONE.
 */
int json_member(const json_t *j, int object, const char *name);

/** The text of value 'i', or NULL if it is not a string or is json_NONE. */
const char *json_text(const json_t *j, int i);

/**
 * Find the first value of the array that is an object's member 'name'.
 *
 * \param[out] first Receives its index, or json_NONE if the array is empty
 *                   or absent.
 * \return \ref result_OK, or \ref result_PARSE_ERROR if the member is not an
 *         array.
 */
result_t json_array(const json_t *j,
                    int           object,
                    const char   *name,
                    int          *first);

/**
 * Read an object's member 'name' as a whole number. This and the readers
 * below leave '*out' as it is, its default, if the member is absent.
 *
 * \param[in] min Least value to accept, -2^53 or more.
 * \param[in] max Greatest value to accept, 2^53 or less.
 * \return \ref result_OK, or \ref result_PARSE_ERROR if the member has the
 *         wrong type, a fraction or a value out of range.
 */
result_t json_whole(const json_t *j,
                    int           object,
                    const char   *name,
                    double        min,
                    double        max,
                    double       *out);

/** As json_whole, for an int. */
result_t json_int(const json_t *j,
                  int           object,
                  const char   *name,
                  int           min,
                  int           max,
                  int          *out);

/** Read an object's member 'name' as a boolean: see json_whole. */
result_t json_bool(const json_t *j, int object, const char *name, int *out);

/**
 * Read an object's member 'name', a string, as its place in names[]: see
 * json_whole. A string that is not there gives \ref result_PARSE_ERROR.
 */
result_t json_choice(const json_t      *j,
                     int                object,
                     const char        *name,
                     const char *const *names,
                     int                nnames,
                     int               *out);

#endif /* DPTLIB_JSON_H */
