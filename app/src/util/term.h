#ifndef SC_TERM_H
#define SC_TERM_H

#include "common.h"

#include <stdbool.h>

/**
 * Return the terminal dimensions
 *
 * Return false if the dimensions could not be retrieved.
 *
 * Otherwise, return true, and:
 *  - if `rows` is not NULL, then the number of rows is written to `*rows`.
 *  - if `columns` is not NULL, then the number of columns is written to
 *    `*columns`.
 */
bool
sc_term_get_size(unsigned *rows, unsigned *cols);

/**
 * Return a copy of `title` with control characters removed
 *
 * C0 control characters, DEL and UTF-8 encoded C1 control characters are
 * stripped.
 *
 * The title may contain a device-provided name, which must not be able to
 * inject terminal escape sequences (for example to terminate the OSC 0
 * sequence emitted by sc_term_set_title() and start another one).
 *
 * Return NULL on allocation failure. The returned string must be freed by
 * the caller.
 */
char *
sc_term_sanitize_title(const char *title);

/**
 * Set the terminal tab/window title
 */
void
sc_term_set_title(const char *title);

/**
 * Request the terminal to save the current title on its stack (if supported).
 */
void
sc_term_save_title(void);

/**
 * Request the terminal to restore the latest title from its stack (if
 * supported).
 */
void
sc_term_restore_title(void);

#endif
