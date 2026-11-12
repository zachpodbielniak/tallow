/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tallow-suet.h - libtallow-suet: run Tallow on suet, the bytecode VM, in
 * process and sandboxed.
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 */

#ifndef TALLOW_SUET_H
#define TALLOW_SUET_H

#include <glib-object.h>

G_BEGIN_DECLS

/**
 * TALLOW_SUET_ERROR:
 *
 * Error domain of #TallowSuet; codes are #TallowSuetError.
 */
#define TALLOW_SUET_ERROR (tallow_suet_error_quark())

/**
 * TallowSuetError:
 * @TALLOW_SUET_ERROR_COMPILE: the program has errors (the message is the
 *   diagnostic report)
 * @TALLOW_SUET_ERROR_UNSUPPORTED: the program uses a construct suet cannot
 *   run yet (the message lists them)
 * @TALLOW_SUET_ERROR_PANIC: the program panicked (a failed `assert`,
 *   `panic()`, an index out of range, a violated contract, ...)
 * @TALLOW_SUET_ERROR_LIMIT: a limit (instructions, memory, call depth) was reached
 * @TALLOW_SUET_ERROR_DENIED: the sandbox refused a request the program made
 * @TALLOW_SUET_ERROR_FAILED: a fallible `main` returned an error
 * @TALLOW_SUET_ERROR_CALL: an external (C or GIR) function could not be called
 *
 * Errors of #TallowSuet.
 */
typedef enum
{
	TALLOW_SUET_ERROR_COMPILE,
	TALLOW_SUET_ERROR_UNSUPPORTED,
	TALLOW_SUET_ERROR_PANIC,
	TALLOW_SUET_ERROR_LIMIT,
	TALLOW_SUET_ERROR_DENIED,
	TALLOW_SUET_ERROR_FAILED,
	TALLOW_SUET_ERROR_CALL
} TallowSuetError;

#define TALLOW_TYPE_SUET (tallow_suet_get_type())

G_DECLARE_FINAL_TYPE(TallowSuet, tallow_suet, TALLOW, SUET, GObject)

GQuark       tallow_suet_error_quark(void);

TallowSuet  *tallow_suet_new(void);

const gchar *tallow_suet_get_std_dir(TallowSuet *self);
void         tallow_suet_set_std_dir(TallowSuet *self, const gchar *dir);
void         tallow_suet_add_include_dir(TallowSuet *self, const gchar *dir);

gint64       tallow_suet_get_max_steps(TallowSuet *self);
void         tallow_suet_set_max_steps(TallowSuet *self, gint64 steps);
gint64       tallow_suet_get_max_memory(TallowSuet *self);
void         tallow_suet_set_max_memory(TallowSuet *self, gint64 bytes);
gint64       tallow_suet_get_max_depth(TallowSuet *self);
void         tallow_suet_set_max_depth(TallowSuet *self, gint64 depth);

gboolean     tallow_suet_get_sandbox(TallowSuet *self);
void         tallow_suet_set_sandbox(TallowSuet *self, gboolean sandbox);
void         tallow_suet_allow_capability(TallowSuet *self, const gchar *capability);
void         tallow_suet_allow_gir(TallowSuet *self, const gchar *pattern);

gboolean     tallow_suet_run_file(TallowSuet *self, const gchar *path, const gchar * const *argv,
                                  gint *exit_status, GError **error);
gboolean     tallow_suet_run_source(TallowSuet *self, const gchar *name, const gchar *source,
                                    const gchar * const *argv, gint *exit_status, GError **error);
gchar       *tallow_suet_disassemble(TallowSuet *self, const gchar *path, const gchar *source, GError **error);

gboolean     tallow_suet_eval(TallowSuet *self, const gchar *input, GError **error);
void         tallow_suet_reset(TallowSuet *self);

G_END_DECLS

#endif /* TALLOW_SUET_H */
