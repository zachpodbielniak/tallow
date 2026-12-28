/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-io.h - printing, files and environment for Tallow programs.
 */

#if !defined(TALLOW_RT_INSIDE) && !defined(TALLOW_RT_COMPILATION)
#error "Only <tallow-rt.h> can be included directly."
#endif

#ifndef TLW_IO_H
#define TLW_IO_H

#include <glib.h>

G_BEGIN_DECLS

/**
 * tlw_print:
 * @s: text
 *
 * `print(s)`: writes @s and a newline to stdout.
 */
void
tlw_print(
	const gchar    *s
);

/**
 * tlw_printerr:
 * @s: text
 *
 * `printerr(s)`: writes @s and a newline to stderr.
 */
void
tlw_printerr(
	const gchar    *s
);

void tlw_write(const gchar *s);
void tlw_write_err(const gchar *s);

/**
 * tlw_file_read:
 * @path: file to read
 * @error: return location for a #GError
 *
 * Returns: (transfer full): the file contents, or %NULL with @error set
 */
gchar *
tlw_file_read(
	const gchar    *path,
	GError        **error
);

/**
 * tlw_file_write:
 * @path: file to replace
 * @contents: new contents
 * @error: return location for a #GError
 *
 * Writes atomically (temporary file + rename) without forcing an fsync.
 *
 * Returns: %TRUE on success
 */
gboolean
tlw_file_write(
	const gchar    *path,
	const gchar    *contents,
	GError        **error
);

gboolean tlw_file_exists(const gchar *path);
gboolean tlw_dir_exists(const gchar *path);

/**
 * tlw_mkdir_p:
 * @path: directory
 * @error: return location for a #GError
 *
 * Returns: %TRUE when @path exists as a directory afterwards
 */
gboolean
tlw_mkdir_p(
	const gchar    *path,
	GError        **error
);

/**
 * tlw_getenv:
 * @name: variable name
 *
 * Returns: (transfer none) (nullable): the value, or %NULL when unset
 */
const gchar *
tlw_getenv(
	const gchar    *name
);

/**
 * tlw_read_stdin:
 * @error: return location for a #GError
 *
 * Returns: (transfer full): everything on stdin
 */
gchar *
tlw_read_stdin(
	GError        **error
);

/**
 * tlw_run_command:
 * @argv: (element-type utf8): program and arguments (argv[0] is looked up
 *   in PATH)
 * @out_result: (out): the exit status (128 + signal when killed)
 * @error: return location for a #GError
 *
 * Runs a command with inherited stdin/stdout/stderr and waits for it.
 *
 * Returns: %TRUE when the command could be started
 */
gboolean
tlw_run_command(
	GPtrArray      *argv,
	gint64         *out_result,
	GError        **error
);

/**
 * tlw_application_run:
 * @app: a #GApplication
 * @args: (element-type utf8): the program's arguments
 *
 * `app.run(args)`: runs @app with @args as argc/argv.
 *
 * Returns: the exit status g_application_run() returns
 */
gint
tlw_application_run(
	GApplication   *app,
	GPtrArray      *args
);

/**
 * tlw_self_exe:
 *
 * The file the running program was started from, with symbolic links
 * resolved: /proc/self/exe on Linux, dyld's answer on macOS.
 *
 * Returns: (transfer full) (nullable): the absolute path, or %NULL when
 *   the system does not say
 */
gchar *
tlw_self_exe(
	void
);

G_END_DECLS

#endif /* TLW_IO_H */
