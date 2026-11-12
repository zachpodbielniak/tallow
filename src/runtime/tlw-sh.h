/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-sh.h - `$(...)` commands, pipelines and globs.
 *
 * A command is built word by word: every word is exactly one argument (no
 * splitting, no /bin/sh). `|` starts a new stage; the stages run in order,
 * each stage's stdout feeding the next stage's stdin, and the pipeline
 * fails when any stage fails (pipefail). Redirections apply to the
 * pipeline: `< file` feeds the first stage, `> file` / `>> file` take the
 * last stage's stdout, `2> file` / `2>> file` its stderr, `2>&1` merges
 * stderr into stdout.
 */

#if !defined(TALLOW_RT_INSIDE) && !defined(TALLOW_RT_COMPILATION)
#error "Only <tallow-rt.h> can be included directly."
#endif

#ifndef TLW_SH_H
#define TLW_SH_H

#include <glib.h>

G_BEGIN_DECLS

typedef struct _TlwCmd TlwCmd;

/**
 * TlwProc:
 *
 * The outcome of a command: exit status, stdout and stderr.
 */
typedef struct _TlwProc TlwProc;

/**
 * tlw_cmd_new: (skip)
 *
 * Returns: (transfer full): an empty command
 */
TlwCmd *
tlw_cmd_new(
	void
);

/**
 * tlw_cmd_word: (skip)
 * @cmd: a command
 * @word: the next argument of the current stage (copied)
 */
void
tlw_cmd_word(
	TlwCmd         *cmd,
	const gchar    *word
);

/**
 * tlw_cmd_pipe: (skip)
 * @cmd: a command
 *
 * Starts the next pipeline stage.
 */
void
tlw_cmd_pipe(
	TlwCmd         *cmd
);

/**
 * tlw_cmd_redirect: (skip)
 * @cmd: a command
 * @op: one of `<`, `>`, `>>`, `2>`, `2>>`, `2>&1`
 * @target: (nullable): the file (NULL for `2>&1`)
 */
void
tlw_cmd_redirect(
	TlwCmd         *cmd,
	const gchar    *op,
	const gchar    *target
);

/**
 * tlw_cmd_output: (skip)
 * @cmd: (transfer full): a command
 * @error: return location for a #GError
 *
 * Value position: runs @cmd and returns its stdout without the trailing
 * newline; a nonzero exit is %TLW_ERROR_COMMAND carrying stderr.
 *
 * Returns: (transfer full) (nullable): stdout, or %NULL on error
 */
gchar *
tlw_cmd_output(
	TlwCmd         *cmd,
	GError        **error
);

/**
 * tlw_cmd_status: (skip)
 * @cmd: (transfer full): a command
 *
 * Status position: runs @cmd with stdout and stderr passed through.
 *
 * Returns: %TRUE when every stage exited 0
 */
gboolean
tlw_cmd_status(
	TlwCmd         *cmd
);

/**
 * tlw_cmd_check: (skip)
 * @cmd: (transfer full): a command
 * @error: return location for a #GError
 *
 * Status position with `?`: like tlw_cmd_status() but a failure is an error.
 *
 * Returns: %TRUE, or %FALSE with @error set
 */
gboolean
tlw_cmd_check(
	TlwCmd         *cmd,
	GError        **error
);

/**
 * tlw_cmd_run: (skip)
 * @cmd: (transfer full): a command
 *
 * `.proc()`: runs @cmd capturing everything; never an error (a command
 * that cannot start has status 127 and the reason in stderr).
 *
 * Returns: (transfer full): the outcome
 */
TlwProc *
tlw_cmd_run(
	TlwCmd         *cmd
);

/**
 * tlw_proc_status: (skip)
 * @proc: an outcome
 *
 * Returns: the exit status of the last stage (or the first failing one)
 */
gint64
tlw_proc_status(
	const TlwProc  *proc
);

/**
 * tlw_proc_stdout: (skip)
 * @proc: an outcome
 *
 * Returns: (transfer none): stdout
 */
const gchar *
tlw_proc_stdout(
	const TlwProc  *proc
);

/**
 * tlw_proc_stderr: (skip)
 * @proc: an outcome
 *
 * Returns: (transfer none): stderr
 */
const gchar *
tlw_proc_stderr(
	const TlwProc  *proc
);

/**
 * tlw_cmd_free: (skip)
 * @cmd: (transfer full) (nullable): a command that was never run
 *
 * Frees a command without running it (the run functions consume theirs);
 * suet releases a command the sandbox refused to run with it.
 */
void
tlw_cmd_free(
	TlwCmd         *cmd
);

/**
 * tlw_proc_free: (skip)
 * @proc: (transfer full) (nullable): an outcome
 */
void
tlw_proc_free(
	TlwProc        *proc
);

/**
 * tlw_glob: (skip)
 * @pattern: a pattern: `*`, `?`, `[a-z]`, `[!x]`, `**` (any depth),
 *   `@(a|b)`, `!(a|b)`
 *
 * `glob"..."`: the matching paths, sorted. Hidden entries match only a
 * pattern segment starting with `.`.
 *
 * Returns: (transfer full) (element-type utf8): the paths
 */
GPtrArray *
tlw_glob(
	const gchar    *pattern
);

/**
 * tlw_glob_match: (skip)
 * @pattern: one path segment's pattern
 * @name: a file name
 *
 * Returns: whether @name matches @pattern
 */
gboolean
tlw_glob_match(
	const gchar    *pattern,
	const gchar    *name
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(TlwProc, tlw_proc_free)

G_END_DECLS

#endif /* TLW_SH_H */
