/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-test.h - shared helpers for the tallow test suite: running
 * commands with a timeout, golden files, temporary directories, and
 * compiling + running a Tallow program end to end.
 */

#ifndef TLW_TEST_H
#define TLW_TEST_H

#include <glib.h>

G_BEGIN_DECLS

/**
 * TlwRun:
 * @status: exit status (128+signal when killed, -1 on spawn failure)
 * @out: captured stdout
 * @err: captured stderr
 */
typedef struct
{
	gint    status;
	gchar  *out;
	gchar  *err;
} TlwRun;

void tlw_run_clear(TlwRun *r);

/**
 * tlw_test_run:
 * @argv: (array zero-terminated=1): command
 * @cwd: (nullable): working directory
 * @stdin_text: (nullable): text fed to stdin
 * @timeout_s: seconds before the child is killed
 * @r: (out caller-allocates): result
 */
void
tlw_test_run(
	const gchar * const *argv,
	const gchar         *cwd,
	const gchar         *stdin_text,
	guint                timeout_s,
	TlwRun              *r
);

/**
 * tlw_test_tmpdir:
 *
 * Returns: (transfer full): a fresh directory under the build tree
 */
gchar *
tlw_test_tmpdir(
	const gchar    *tag
);

/**
 * tlw_test_golden:
 * @path: golden file
 * @actual: produced text
 *
 * Compares @actual with @path. With TLW_UPDATE_GOLDEN=1 rewrites @path
 * instead. Fails the test with a unified diff on mismatch.
 */
void
tlw_test_golden(
	const gchar    *path,
	const gchar    *actual
);

/**
 * tlw_test_read:
 * @path: file
 *
 * Returns: (transfer full) (nullable): contents or %NULL when missing
 */
gchar *
tlw_test_read(
	const gchar    *path
);

/**
 * TlwCompiler:
 * @name: "tallow"
 * @path: executable
 * @render_sub: TRUE when the compiler takes a `render` subcommand
 */
typedef struct
{
	const gchar *name;
	const gchar *path;
	gboolean     render_sub;
} TlwCompiler;

/**
 * tlw_test_compilers:
 * @out_n: (out): count
 *
 * The compilers under test (since 0.11.0 only tallow, TLW_TALLOW); a list so
 * a second compiler can be compared again. Formerly tallow0 and, when built,
 * the self-hosted tallow (TLW_TALLOW).
 *
 * Returns: (transfer none): static array
 */
const TlwCompiler *
tlw_test_compilers(
	guint  *out_n
);

/**
 * tlw_test_render:
 * @c: compiler
 * @tlw: source path
 * @cwd: directory to run in (diagnostic paths are relative to it)
 * @out_c: (nullable): output C path, or NULL for --check
 * @r: (out caller-allocates): result of the compiler run
 */
void
tlw_test_render(
	const TlwCompiler  *c,
	const gchar        *tlw,
	const gchar        *cwd,
	const gchar        *out_c,
	TlwRun             *r
);

/**
 * tlw_test_render_flags:
 * @c: compiler
 * @tlw: source path
 * @cwd: directory to run in
 * @out_c: (nullable): output C path, or NULL for --check
 * @flags: (nullable): extra render options, one per line (a case's
 *   NAME.flags, e.g. `--reloadable`)
 * @r: (out caller-allocates): result of the compiler run
 */
void
tlw_test_render_flags(
	const TlwCompiler  *c,
	const gchar        *tlw,
	const gchar        *cwd,
	const gchar        *out_c,
	const gchar        *flags,
	TlwRun             *r
);

/**
 * tlw_test_build_c:
 * @c_file: generated C
 * @exe: output executable
 * @r: (out caller-allocates): gcc result (stderr holds warnings)
 *
 * Compiles generated C with the zero-warning flags plus -Werror.
 */
void
tlw_test_build_c(
	const gchar    *c_file,
	const gchar    *exe,
	TlwRun         *r
);

/**
 * tlw_test_build_c_pkgs:
 * @c_file: generated C
 * @exe: output executable
 * @pkgs: (nullable): extra pkg-config packages, space separated
 * @r: (out caller-allocates): gcc result
 */
void
tlw_test_build_c_pkgs(
	const gchar    *c_file,
	const gchar    *exe,
	const gchar    *pkgs,
	TlwRun         *r
);

G_END_DECLS

#endif /* TLW_TEST_H */
