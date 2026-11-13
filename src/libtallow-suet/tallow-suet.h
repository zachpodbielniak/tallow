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
 * @TALLOW_SUET_ERROR_NOT_LOADED: tallow_suet_call() or a #TallowSuetValue
 *   needs a program loaded with tallow_suet_load_file() (or the value
 *   belongs to a program loaded before the current one); since 0.23
 * @TALLOW_SUET_ERROR_NOT_FOUND: the loaded program has no function of that
 *   name; since 0.23
 * @TALLOW_SUET_ERROR_ARGS: arguments or a result could not be marshalled
 *   (wrong count, wrong type, a value of another #TallowSuet); since 0.23
 * @TALLOW_SUET_ERROR_BUSY: the #TallowSuet is running (a host function
 *   called back into the machine that called it); since 0.23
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
	TALLOW_SUET_ERROR_CALL,
	TALLOW_SUET_ERROR_NOT_LOADED,
	TALLOW_SUET_ERROR_NOT_FOUND,
	TALLOW_SUET_ERROR_ARGS,
	TALLOW_SUET_ERROR_BUSY
} TallowSuetError;

#define TALLOW_TYPE_SUET (tallow_suet_get_type())

G_DECLARE_FINAL_TYPE(TallowSuet, tallow_suet, TALLOW, SUET, GObject)

/**
 * TallowSuetValue:
 *
 * A value of the loaded program's machine that the host holds: a GC root
 * while any reference is alive. It belongs to the #TallowSuet that made it
 * (and keeps it alive) and to the program loaded then: after another
 * tallow_suet_load_file() it can no longer be used. Since 0.23.
 */
typedef struct _TallowSuetValue TallowSuetValue;

#define TALLOW_TYPE_SUET_VALUE (tallow_suet_value_get_type())

/**
 * TallowSuetHostFunc:
 * @self: the #TallowSuet running the program
 * @args: (array length=n_args): the arguments, marshalled by their Tallow types
 * @n_args: how many
 * @result: (out caller-allocates): an unset #GValue to set to the result
 *   (left unset for `()` and `none`)
 * @user_data: the data given to tallow_suet_add_host_function()
 * @error: return location for the function's error
 *
 * A host function bound to an `extern fn` symbol. It runs on the thread
 * that called into @self, which is busy meanwhile: calling back into @self
 * fails with %TALLOW_SUET_ERROR_BUSY. Since 0.23.
 *
 * Returns: %FALSE (with @error set) when it failed: a `! GError` extern
 *   returns @error to the program as an error value, any other ends the
 *   run with @error
 */
typedef gboolean (*TallowSuetHostFunc)(TallowSuet *self, const GValue *args, guint n_args, GValue *result,
                                       gpointer user_data, GError **error);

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
gboolean     tallow_suet_get_restrict_gir(TallowSuet *self);
void         tallow_suet_set_restrict_gir(TallowSuet *self, gboolean restrict_gir);

gboolean     tallow_suet_run_file(TallowSuet *self, const gchar *path, const gchar * const *argv,
                                  gint *exit_status, GError **error);
gboolean     tallow_suet_run_source(TallowSuet *self, const gchar *name, const gchar *source,
                                    const gchar * const *argv, gint *exit_status, GError **error);
gchar       *tallow_suet_disassemble(TallowSuet *self, const gchar *path, const gchar *source, GError **error);

gboolean     tallow_suet_eval(TallowSuet *self, const gchar *input, GError **error);
void         tallow_suet_reset(TallowSuet *self);

/* host bindings (since 0.23) */
void         tallow_suet_add_module_source(TallowSuet *self, const gchar *module_name, const gchar *source);
void         tallow_suet_add_host_function(TallowSuet *self, const gchar *symbol, TallowSuetHostFunc func,
                                           gpointer user_data, GDestroyNotify destroy);

gboolean     tallow_suet_load_file(TallowSuet *self, const gchar *path, GError **error);
gboolean     tallow_suet_load_source(TallowSuet *self, const gchar *name, const gchar *source, GError **error);
gboolean     tallow_suet_is_loaded(TallowSuet *self);
void         tallow_suet_unload(TallowSuet *self);
gboolean     tallow_suet_has_function(TallowSuet *self, const gchar *name);
gchar      **tallow_suet_list_functions(TallowSuet *self);
gboolean     tallow_suet_get_function_signature(TallowSuet *self, const gchar *name, gchar ***param_names,
                                                gchar ***param_types, gchar **result_type, gboolean *fallible,
                                                GError **error);
gboolean     tallow_suet_call(TallowSuet *self, const gchar *name, const GValue *args, guint n_args, GValue *result,
                              GError **error);

GType            tallow_suet_value_get_type(void);
TallowSuetValue *tallow_suet_value_ref(TallowSuetValue *value);
void             tallow_suet_value_unref(TallowSuetValue *value);
TallowSuet      *tallow_suet_value_get_suet(TallowSuetValue *value);
const gchar     *tallow_suet_value_get_type_name(TallowSuetValue *value);
GVariant        *tallow_suet_value_to_variant(TallowSuetValue *value, GError **error);
TallowSuetValue *tallow_suet_value_get_child(TallowSuetValue *value, const gchar *key, GError **error);
gint64           tallow_suet_value_get_length(TallowSuetValue *value, GError **error);
gchar           *tallow_suet_value_dup_variant_name(TallowSuetValue *value, GError **error);
TallowSuetValue *tallow_suet_value_new_from_variant(TallowSuet *self, const gchar *type_name, GVariant *variant,
                                                    GError **error);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(TallowSuetValue, tallow_suet_value_unref)

G_END_DECLS

#endif /* TALLOW_SUET_H */
