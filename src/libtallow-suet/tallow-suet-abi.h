/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tallow-suet-abi.h - the part of libtallow-suet's API whose C signatures
 * Tallow cannot write: the host function type, and the functions taking
 * out parameters, string vectors or GValue arrays.
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 *
 * Include <tallow-suet.h>, not this file. The library is Tallow
 * (src/compiler/suet/api.tlw); these functions are its top-level inline c
 * block, a thin edge over Tallow functions.
 */

#ifndef TALLOW_SUET_ABI_H
#define TALLOW_SUET_ABI_H

#include <glib-object.h>

G_BEGIN_DECLS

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
 * fails with %TALLOW_SUET_ERROR_BUSY. Inside a #TallowSuetTask's slice it
 * may suspend the program instead of answering now:
 * tallow_suet_host_yield() (since 0.38). Since 0.23.
 *
 * Returns: %FALSE (with @error set) when it failed: a `! GError` extern
 *   returns @error to the program as an error value, any other ends the
 *   run with @error
 */
typedef gboolean (*TallowSuetHostFunc)(TallowSuet *self, const GValue *args, guint n_args, GValue *result,
                                       gpointer user_data, GError **error);

/**
 * tallow_suet_run_file:
 * @self: a #TallowSuet
 * @path: a Tallow program
 * @argv: (nullable) (array zero-terminated=1): its arguments, the program's
 *   name first (%NULL: just @path)
 * @exit_status: (out) (optional): its exit status
 * @error: return location for a #TallowSuetError
 *
 * Checks, compiles and runs the program on the VM under this host's
 * limits and sandbox. Its output goes to the process's stdout and stderr.
 *
 * Returns: %TRUE when it ran to an end (its exit status set)
 */
gboolean     tallow_suet_run_file(TallowSuet *self, const gchar *path, const gchar * const *argv,
                                  gint *exit_status, GError **error);

/**
 * tallow_suet_run_source:
 * @self: a #TallowSuet
 * @name: a file name for the program (diagnostics, relative imports)
 * @source: the program's text
 * @argv: (nullable) (array zero-terminated=1): its arguments, the program's
 *   name first (%NULL: just @name)
 * @exit_status: (out) (optional): its exit status
 * @error: return location for a #TallowSuetError
 *
 * Like tallow_suet_run_file() for text that never had a file.
 *
 * Returns: %TRUE when it ran to an end (its exit status set)
 */
gboolean     tallow_suet_run_source(TallowSuet *self, const gchar *name, const gchar *source,
                                    const gchar * const *argv, gint *exit_status, GError **error);

/**
 * tallow_suet_add_host_function:
 * @self: a #TallowSuet
 * @symbol: the C symbol of an `extern fn` (`extern fn now() -> i64 = "szzl_now";`)
 * @func: (scope notified) (closure user_data) (destroy destroy): the host
 *   function called instead of a C function
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data when the binding is replaced or
 *   @self finalized
 *
 * Binds @symbol to @func: every program this host runs calls @func for
 * an `extern fn` with that symbol, with the arguments marshalled by their
 * Tallow types (docs/reference/libtallow-suet.org has the table), and
 * marshals the result it sets back by the extern's result type. A bound
 * symbol is the host's grant: the sandbox lets the call through like the
 * standard library's functions (it needs no `ffi`). Binding a symbol again
 * replaces the function. Takes effect for the next load, run or REPL
 * session.
 *
 * Since: 0.23
 */
void         tallow_suet_add_host_function(TallowSuet *self, const gchar *symbol, TallowSuetHostFunc func,
                                           gpointer user_data, GDestroyNotify destroy);

/**
 * tallow_suet_list_functions:
 * @self: a #TallowSuet
 *
 * Returns: (transfer full) (array zero-terminated=1): the functions of
 *   the loaded program the host can call, sorted (empty when none is loaded)
 *
 * Since: 0.23
 */
gchar      **tallow_suet_list_functions(TallowSuet *self);

/**
 * tallow_suet_get_function_signature:
 * @self: a #TallowSuet
 * @name: a function of the loaded program
 * @param_names: (out) (optional) (array zero-terminated=1) (transfer full):
 *   its parameter names, in order
 * @param_types: (out) (optional) (array zero-terminated=1) (transfer full):
 *   their Tallow types ("i64", "State", "[str]", "?str", "(State, str)")
 * @result_type: (out) (optional) (transfer full): the Tallow type of its
 *   result ("()" when it returns nothing; for a `! GError` function the
 *   type of its success value)
 * @fallible: (out) (optional): whether it is `! GError`
 * @error: return location for a #TallowSuetError
 *
 * The signature of a function tallow_suet_call() can call, so a host can
 * check a plugin's entry points when it loads it rather than at the first
 * call. The type names are those of tallow_suet_value_get_type_name() and
 * of the marshalling table. Fails with %TALLOW_SUET_ERROR_NOT_LOADED when
 * no program is loaded and %TALLOW_SUET_ERROR_NOT_FOUND when it has no
 * such function.
 *
 * Returns: %TRUE when the function exists (the out arguments set)
 *
 * Since: 0.25.1
 */
gboolean     tallow_suet_get_function_signature(TallowSuet *self, const gchar *name, gchar ***param_names,
                                                gchar ***param_types, gchar **result_type, gboolean *fallible,
                                                GError **error);

/**
 * tallow_suet_call:
 * @self: a #TallowSuet
 * @name: a function of the loaded program
 * @args: (array length=n_args) (nullable): its arguments
 * @n_args: how many
 * @result: (out caller-allocates) (optional): receives the result
 * @error: return location for a #TallowSuetError
 *
 * Calls one function of the program loaded with tallow_suet_load_file().
 * The arguments are marshalled by the function's parameter types: a plain
 * #GValue for scalars, strings and `[str]`, a #GVariant of the type's
 * GVariant form, or a #TallowSuetValue of the same type
 * (docs/reference/libtallow-suet.org has the table). The result's
 * representation follows @result: unset (%G_VALUE_INIT) gets the plain
 * #GValue for scalars, strings and `[str]` and a #TallowSuetValue for
 * anything else; initialised to %G_TYPE_VARIANT it gets the GVariant form;
 * to %TALLOW_TYPE_SUET_VALUE, a #TallowSuetValue; to another type, the plain
 * value transformed to it. A `()` or `none` result leaves @result unset.
 *
 * Each call runs under the current limits (#TallowSuet:max-steps counts
 * from zero for every call, #TallowSuet:max-memory measures the whole
 * heap) and sandbox. A call that fails (a panic, a limit, a denied
 * request, an error value of a `! GError` function: %TALLOW_SUET_ERROR_FAILED,
 * or the original domain and code when the error came from a host
 * function or a GIR call) leaves the heap and every #TallowSuetValue as
 * they were. Calling back from a host function fails with
 * %TALLOW_SUET_ERROR_BUSY, and so does a call while a #TallowSuetTask runs
 * on @self. The call runs to its end; tallow_suet_begin_call() runs one in
 * slices. A host function cannot suspend it (tallow_suet_host_yield()
 * returns %FALSE).
 *
 * Returns: %TRUE when the function returned
 *
 * Since: 0.23
 */
gboolean     tallow_suet_call(TallowSuet *self, const gchar *name, const GValue *args, guint n_args, GValue *result,
                              GError **error);

/**
 * tallow_suet_begin_call:
 * @self: a #TallowSuet with a program loaded
 * @name: a function of the loaded program
 * @args: (array length=n_args) (nullable): its arguments
 * @n_args: how many
 * @error: return location for a #TallowSuetError
 *
 * Starts a call like tallow_suet_call() without running it: the
 * arguments are marshalled the same way and the function is entered, and
 * nothing runs until tallow_suet_task_resume(). The call then runs in
 * slices of as many instructions as each resume allows, and may be
 * suspended by a host function (tallow_suet_host_yield()) until the host
 * has that function's result: a sandboxed program run a little every
 * game tick, say.
 *
 * The task's limits and sandbox are those of the moment it begins:
 * #TallowSuet:max-steps counts every instruction of the call over all its
 * slices (a hard limit, %TALLOW_SUET_ERROR_LIMIT), memory and call depth
 * apply as in a call. A #TallowSuet runs one task at a time: until the
 * task has ended (returned, failed or been cancelled), tallow_suet_call(),
 * another tallow_suet_begin_call(), tallow_suet_load_file() and
 * tallow_suet_value_new_from_variant() fail with
 * %TALLOW_SUET_ERROR_BUSY; reading #TallowSuetValue<!-- -->s, running
 * other programs (tallow_suet_run_file()) and the REPL work meanwhile.
 *
 * Returns: (transfer full) (nullable): the task, or %NULL with @error
 *   set (no program loaded, no such function, wrong arguments, busy)
 *
 * Since: 0.38
 */
TallowSuetTask *tallow_suet_begin_call(TallowSuet *self, const gchar *name, const GValue *args, guint n_args,
                                       GError **error);

/**
 * tallow_suet_task_resume:
 * @task: a #TallowSuetTask
 * @max_steps: the most instructions this slice may run (0: no budget,
 *   run until the call returns, fails or yields)
 * @error: return location for a #TallowSuetError
 *
 * Runs one slice of the call. What it returns:
 *
 * - %TALLOW_SUET_TASK_STATUS_RUNNING: @max_steps instructions ran; the
 *   call is kept where it stopped, resume it again (on any thread, one
 *   at a time);
 * - %TALLOW_SUET_TASK_STATUS_YIELDED: a host function called
 *   tallow_suet_host_yield(); the next resume gives it the value of
 *   tallow_suet_task_set_resume_value() as its result;
 * - %TALLOW_SUET_TASK_STATUS_DONE: the function returned:
 *   tallow_suet_task_get_result();
 * - %TALLOW_SUET_TASK_STATUS_FAILED, with @error set: the call ended as
 *   tallow_suet_call() would have failed (a panic, a limit, a denied
 *   request, an error value, a resume value that does not fit the host
 *   function's result type: %TALLOW_SUET_ERROR_ARGS), or it was cancelled
 *   (%TALLOW_SUET_ERROR_CANCELLED). The task is over: the heap and every
 *   #TallowSuetValue are kept, the #TallowSuet can call again.
 *
 * Resuming a task that has ended returns its status again (the error
 * again for a failed one). Called from a host function of the same
 * #TallowSuet it returns %TALLOW_SUET_TASK_STATUS_FAILED with
 * %TALLOW_SUET_ERROR_BUSY and leaves the task as it was.
 *
 * Returns: the task's status
 *
 * Since: 0.38
 */
TallowSuetTaskStatus tallow_suet_task_resume(TallowSuetTask *task, guint64 max_steps, GError **error);

/**
 * tallow_suet_task_set_resume_value:
 * @task: a #TallowSuetTask
 * @value: (nullable): the result of the host function that yielded, as a
 *   host function would set it (a plain #GValue, a #GVariant, a
 *   #TallowSuetValue); %NULL or unset for `()` and `none`
 *
 * Sets what the next tallow_suet_task_resume() of a
 * %TALLOW_SUET_TASK_STATUS_YIELDED task gives the suspended host call
 * (copied; used once). It is marshalled by the extern's result type when
 * the task resumes; one that does not fit fails the task with
 * %TALLOW_SUET_ERROR_ARGS.
 *
 * Since: 0.38
 */
void         tallow_suet_task_set_resume_value(TallowSuetTask *task, const GValue *value);

/**
 * tallow_suet_task_get_result:
 * @task: a #TallowSuetTask that returned (%TALLOW_SUET_TASK_STATUS_DONE)
 * @result: (out caller-allocates): receives the result
 * @error: return location for a #TallowSuetError
 *
 * The function's result, as tallow_suet_call() gives it: an unset @result
 * gets the plain #GValue for scalars, strings and `[str]` and a
 * #TallowSuetValue for anything else; initialised to %G_TYPE_VARIANT it
 * gets the GVariant form; to another type, the value transformed. A `()`
 * or `none` result leaves @result unset. The task keeps its result: it
 * can be read again.
 *
 * Returns: %TRUE when @result was set (%TALLOW_SUET_ERROR_ARGS when the
 *   task has not returned or the result does not convert)
 *
 * Since: 0.38
 */
gboolean     tallow_suet_task_get_result(TallowSuetTask *task, GValue *result, GError **error);

G_END_DECLS

#endif /* TALLOW_SUET_ABI_H */
