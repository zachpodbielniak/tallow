/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-core.h - error domain, aborts, bounds checks, boxing and the
 * program entry glue used by generated code.
 */

#if !defined(TALLOW_RT_INSIDE) && !defined(TALLOW_RT_COMPILATION)
#error "Only <tallow-rt.h> can be included directly."
#endif

#ifndef TLW_CORE_H
#define TLW_CORE_H

#include <glib.h>

G_BEGIN_DECLS

/**
 * TLW_ERROR:
 *
 * Error domain for errors raised by Tallow code with `fail("...")` and by
 * the runtime itself.
 */
#define TLW_ERROR (tlw_error_quark())

/**
 * TlwError:
 * @TLW_ERROR_FAILED: generic failure raised by `fail("message")`
 * @TLW_ERROR_COMMAND: an external command exited nonzero or died
 * @TLW_ERROR_PARSE: text could not be parsed into the declared type
 * @TLW_ERROR_INLINE: an inline block (lua, bash) failed or returned the
 *   wrong type
 * @TLW_ERROR_TEST: a `test` block assertion failed
 *
 * Error codes in the #TLW_ERROR domain.
 */
typedef enum
{
	TLW_ERROR_FAILED,
	TLW_ERROR_COMMAND,
	TLW_ERROR_PARSE,
	TLW_ERROR_INLINE,
	TLW_ERROR_TEST
} TlwError;

GQuark
tlw_error_quark(
	void
);

/**
 * tlw_unreachable:
 *
 * Marks a point the compiler proved cannot be reached (after an exhaustive
 * `match` whose arms all return). Aborts with a message if reached anyway.
 */
G_GNUC_NORETURN void
tlw_unreachable(
	void
);

/**
 * TLW_CONTRACTS:
 *
 * Whether `requires`, `ensures` and loop `invariant` clauses are checked
 * at run time (tallow 0.15). On by default; compile the generated C with
 * `-DTLW_CONTRACTS=0` to drop the checks (gcc then removes them as dead
 * code).
 */
#ifndef TLW_CONTRACTS
#define TLW_CONTRACTS 1
#endif

/**
 * tlw_contract_failed:
 * @kind: "requires", "ensures", "invariant" or "decreases"
 * @where: "file.tlw:line", the clause's position
 * @text: the condition's source text
 *
 * Calls this thread's handler (tlw_contract_set_handler(), 0.35.4) when
 * one is set; otherwise, or if it returns, prints "tallow: contract
 * violated: @kind @text (@where)" to stderr and aborts.
 */
G_GNUC_NORETURN void
tlw_contract_failed(
	const gchar    *kind,
	const gchar    *where,
	const gchar    *text
);

/**
 * TlwContractHandler:
 * @kind: "requires", "ensures", "invariant" or "decreases"
 * @where: "file.tlw:line", the clause's position
 * @text: the condition's source text
 * @user_data: the data given to tlw_contract_set_handler()
 *
 * Called by tlw_contract_failed() instead of printing and aborting
 * (tallow 0.35.4). It must not return normally: it leaves with a
 * `longjmp()` to a point its host set up before calling into Tallow, or
 * exits. If it returns, tlw_contract_failed() prints and aborts as
 * though no handler were set.
 */
typedef void (*TlwContractHandler)(
	const gchar    *kind,
	const gchar    *where,
	const gchar    *text,
	gpointer        user_data
);

/**
 * tlw_contract_set_handler: (skip)
 * @handler: (nullable): the handler, or %NULL for the default (abort)
 * @user_data: data passed to @handler
 *
 * Sets this thread's contract-violation handler (tallow 0.35.4). A host
 * that calls compiled Tallow on behalf of something it does not trust
 * (a plugin's arguments) installs one around the call and turns a
 * violated `requires` into an error instead of an abort:
 *
 * |[<!-- language="C" -->
 * static __thread sigjmp_buf *jump;
 * static void on_violation(const gchar *k, const gchar *w, const gchar *t, gpointer d)
 * { siglongjmp(*jump, 1); }
 * ]|
 *
 * Nothing the violated function allocated after the check is freed:
 * a `requires` is checked before the body runs, an `ensures` after it.
 * The handler is per thread, so a host restores the old one (from
 * tlw_contract_get_handler()) when the call returns.
 */
void
tlw_contract_set_handler(
	TlwContractHandler    handler,
	gpointer              user_data
);

/**
 * tlw_contract_get_handler: (skip)
 * @user_data: (out) (optional): where to store the handler's data
 *
 * Returns: (nullable): this thread's contract-violation handler, %NULL
 *   for the default
 */
TlwContractHandler
tlw_contract_get_handler(
	gpointer    *user_data
);

/**
 * tlw_contract_begin:
 *
 * Starts evaluating a contract clause (tallow 0.32.3). A clause is
 * checked only when no other clause is being evaluated on this thread:
 * contract evaluation does not re-check contracts, so a clause that calls
 * its own function (or another contracted one) runs those calls
 * unchecked. Pair a %TRUE return with tlw_contract_end().
 *
 * Returns: %TRUE when the clause is to be checked now, %FALSE inside
 *   another clause's evaluation
 */
gboolean
tlw_contract_begin(
	void
);

/**
 * tlw_contract_end:
 * @ok: the clause's value
 *
 * Ends evaluating the contract clause tlw_contract_begin() started.
 *
 * Returns: @ok
 */
gboolean
tlw_contract_end(
	gboolean    ok
);

/**
 * tlw_fuzz_alarm:
 * @secs: seconds until the process is stopped by SIGALRM; 0 cancels
 *
 * Arms (or cancels) the per-input timer of a `tallow fuzz` harness
 * (tallow.fuzz's fuzz_alarm, 0.34). A runtime function rather than
 * `inline c`, so the suet backend calls the same timer.
 */
void
tlw_fuzz_alarm(
	gint64    secs
);

/**
 * TlwPanicHandler:
 * @message: (nullable): what went wrong
 * @user_data: (closure): the data given to tlw_panic_set_handler()
 *
 * Called by tlw_panic() instead of aborting. It leaves with a longjmp()
 * (or ends the thread or process); if it returns, tlw_panic() aborts as
 * without one.
 *
 * Since: 0.42.0
 */
typedef void (*TlwPanicHandler)(
	const gchar    *message,
	gpointer        user_data
);

/**
 * tlw_panic_set_handler: (skip)
 * @handler: (nullable): the calling thread's panic handler, or %NULL
 * @user_data: data for @handler
 *
 * Sets the calling thread's panic handler (%NULL: abort, the default). It
 * is for a host that calls runtime functions for a program it must
 * outlive: suet installs one around each foreign call, so a panic there
 * ends the program and not the process. What the panicking function had
 * allocated is not released by the longjmp().
 *
 * Since: 0.42.0
 */
void
tlw_panic_set_handler(
	TlwPanicHandler    handler,
	gpointer           user_data
);

/**
 * tlw_panic_get_handler: (skip)
 * @user_data: (out) (optional): receives the handler's data
 *
 * Returns: (nullable): the calling thread's panic handler
 *
 * Since: 0.42.0
 */
TlwPanicHandler
tlw_panic_get_handler(
	gpointer    *user_data
);

/**
 * tlw_panic:
 * @message: what went wrong
 *
 * Prints "tallow: panic: @message" to stderr and aborts, unless the
 * calling thread has a handler (tlw_panic_set_handler()). Used by
 * `panic("...")` and failed runtime checks.
 */
G_GNUC_NORETURN void
tlw_panic(
	const gchar    *message
);

/**
 * tlw_index:
 * @index: index requested by Tallow code
 * @len: length of the container
 *
 * Bounds check for `xs[i]`. Panics when @index is negative or not below
 * @len.
 *
 * Returns: @index as a #guint
 */
guint
tlw_index(
	gint64      index,
	guint       len
);

/**
 * tlw_replace_ptr:
 * @slot: (not nullable): the address of a pointer slot (a variable, a
 *   field or an array element)
 * @value: (transfer full) (nullable): the new value of the slot
 *
 * Stores @value in the slot and hands back what it held: `take(x.f)` and
 * `replace(x.f, v)` (tallow 0.25.0). The slot keeps a valid value, so an
 * owner can give one field up without being moved.
 *
 * Returns: (transfer full) (nullable): the old value of the slot
 */
gpointer
tlw_replace_ptr(
	gpointer    slot,
	gpointer    value
);

/**
 * tlw_exit:
 * @code: process exit status
 *
 * Flushes stdout/stderr and exits the process.
 */
G_GNUC_NORETURN void
tlw_exit(
	gint64      code
);

/**
 * tlw_bool_str:
 * @value: a boolean
 *
 * Returns: (transfer none): "true" or "false", used by interpolation
 */
const gchar *
tlw_bool_str(
	gboolean    value
);

/**
 * tlw_args_new:
 * @argc: argument count from main()
 * @argv: (array length=argc): argument vector from main()
 *
 * Builds the `args: [str]` view handed to a Tallow `main`. The array does
 * not own the strings; they belong to the C runtime.
 *
 * Returns: (transfer full) (element-type utf8): a #GPtrArray of borrowed
 *   strings, %NULL terminated past its length
 */
GPtrArray *
tlw_args_new(
	gint        argc,
	gchar     **argv
);

/**
 * tlw_args_argv:
 * @args: (element-type utf8): an args array from tlw_args_new()
 * @out_argc: (out): receives the count
 *
 * Lowers `[str]` back to argc/argv for C APIs that want them.
 *
 * Returns: (transfer none): the NULL-terminated vector inside @args
 */
gchar **
tlw_args_argv(
	GPtrArray  *args,
	gint       *out_argc
);

/**
 * tlw_unwrap:
 * @p: (nullable): a pointer from an optional
 *
 * `x.unwrap()` on a pointer optional: panics on %NULL.
 *
 * Returns: (transfer none): @p
 */
gpointer
tlw_unwrap(
	gconstpointer   p
);

/**
 * tlw_expect:
 * @p: (nullable): a pointer from an optional
 * @why: why it cannot be %NULL
 *
 * `x.expect("why")`: panics on %NULL with @why in the message.
 *
 * Returns: (transfer none): @p
 */
gpointer
tlw_expect(
	gconstpointer   p,
	const gchar    *why
);

/**
 * tlw_report_error:
 * @prog: argv[0]
 * @error: the error a fallible `main` returned
 *
 * Prints "prog: error: message" to stderr.
 */
void
tlw_report_error(
	const gchar    *prog,
	const GError   *error
);

/* boxing for scalar values stored in GHashTable / map values */
gpointer tlw_box_i64(gint64 v);
gpointer tlw_box_u64(guint64 v);
gpointer tlw_box_f64(gdouble v);
gpointer tlw_box_int(gint v);
gpointer tlw_box_bool(gboolean v);

/* int64 keys for {i64: V} maps */
guint    tlw_i64_hash(gconstpointer key);
gboolean tlw_i64_equal(gconstpointer a, gconstpointer b);

G_END_DECLS

#endif /* TLW_CORE_H */
