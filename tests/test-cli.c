/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * test-cli.c - command-line behaviour of tallow0 and tallow: help with
 * examples, version, license, usage errors and exit codes, and
 * `tallow build` producing a runnable program.
 */

#include "tlw-test.h"

#include <string.h>

static void
run_args(
	const gchar    *bin,
	const gchar    *a1,
	const gchar    *a2,
	TlwRun         *r
){
	const gchar *argv[4];

	argv[0] = bin;
	argv[1] = a1;
	argv[2] = a2;
	argv[3] = NULL;
	tlw_test_run(argv, NULL, NULL, 60, r);
}

static void
test_info_flags(
	gconstpointer   data
){
	const TlwCompiler *c;
	TlwRun r;

	c = data;
	run_args(c->path, "--help", NULL, &r);
	g_assert_cmpint(r.status, ==, 0);
	g_assert_nonnull(strstr(r.out, "Examples:"));
	g_assert_nonnull(strstr(r.out, "Tallow Ain't Like Lame Obsolete Wrappers"));
	tlw_run_clear(&r);

	run_args(c->path, "--version", NULL, &r);
	g_assert_cmpint(r.status, ==, 0);
	g_assert_true(g_str_has_prefix(r.out, c->name));
	tlw_run_clear(&r);

	run_args(c->path, "--license", NULL, &r);
	g_assert_cmpint(r.status, ==, 0);
	g_assert_nonnull(strstr(r.out, "GNU Affero General Public License"));
	tlw_run_clear(&r);
}

static void
test_usage_errors(
	gconstpointer   data
){
	const TlwCompiler *c;
	TlwRun r;

	c = data;
	/* no file: usage error 2 */
	run_args(c->path, NULL, NULL, &r);
	g_assert_cmpint(r.status, ==, 2);
	tlw_run_clear(&r);
	run_args(c->path, "--bogus-option", "x.tlw", &r);
	g_assert_cmpint(r.status, ==, 2);
	tlw_run_clear(&r);
	/* unreadable file: compile error 1 with E0802 */
	if (c->render_sub)
		run_args(c->path, "check", "/nonexistent/x.tlw", &r);
	else
		run_args(c->path, "--check", "/nonexistent/x.tlw", &r);
	g_assert_cmpint(r.status, ==, 1);
	g_assert_nonnull(strstr(r.err, "E0802"));
	tlw_run_clear(&r);
}

static void
test_build(
	void
){
	const TlwCompiler *list;
	guint n;
	guint i;

	list = tlw_test_compilers(&n);
	for (i = 0; i < n; i++) {
		g_autofree gchar *dir = NULL;
		g_autofree gchar *exe = NULL;
		g_autofree gchar *src = NULL;
		const gchar *argv[7];
		TlwRun r;

		if (!list[i].render_sub)
			continue;
		dir = tlw_test_tmpdir("cli-build");
		exe = g_build_filename(dir, "hello", NULL);
		src = g_build_filename(TLW_TEST_SRCDIR, "tests", "corpus", "run", "hello.tlw", NULL);
		argv[0] = list[i].path;
		argv[1] = "build";
		argv[2] = src;
		argv[3] = "-o";
		argv[4] = exe;
		argv[5] = NULL;
		tlw_test_run(argv, NULL, NULL, 120, &r);
		if (r.status != 0)
			g_error("tallow build failed:\n%s", r.err);
		tlw_run_clear(&r);
		argv[0] = exe;
		argv[1] = NULL;
		tlw_test_run(argv, NULL, NULL, 30, &r);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_cmpstr(r.out, ==, "hello, world\n");
		tlw_run_clear(&r);
	}
}

/*
 * test_build_gir:
 *
 * `tallow build` links the pkg-config packages named by every imported GIR
 * repository: a GTK 4 program builds with no extra flags. Skipped without
 * gtk4-devel; the program prints "no display" or, when GTK finds a
 * display anyway, "built".
 */
static void
test_build_gir(
	void
){
	const TlwCompiler *list;
	guint n;
	guint i;
	gint status;

	if (!g_spawn_command_line_sync("pkg-config --exists gtk4", NULL, NULL, &status, NULL) ||
	    !g_spawn_check_wait_status(status, NULL)) {
		g_test_skip("gtk4 development files not installed");
		return;
	}
	list = tlw_test_compilers(&n);
	for (i = 0; i < n; i++) {
		g_autofree gchar *dir = NULL;
		g_autofree gchar *exe = NULL;
		g_autofree gchar *src = NULL;
		const gchar *argv[8];
		TlwRun r;

		if (!list[i].render_sub)
			continue;
		dir = tlw_test_tmpdir("cli-build-gir");
		exe = g_build_filename(dir, "window", NULL);
		src = g_build_filename(TLW_TEST_SRCDIR, "tests", "corpus", "gir", "gtk_window.tlw", NULL);
		argv[0] = list[i].path;
		argv[1] = "build";
		argv[2] = src;
		argv[3] = "-o";
		argv[4] = exe;
		argv[5] = NULL;
		tlw_test_run(argv, NULL, NULL, 300, &r);
		if (r.status != 0)
			g_error("tallow build of a GTK program failed:\n%s", r.err);
		tlw_run_clear(&r);
		argv[0] = "env";
		argv[1] = "-u";
		argv[2] = "DISPLAY";
		argv[3] = "-u";
		argv[4] = "WAYLAND_DISPLAY";
		argv[5] = exe;
		argv[6] = NULL;
		tlw_test_run(argv, NULL, NULL, 30, &r);
		g_assert_cmpint(r.status, ==, 0);
		/* GTK may still find a compositor socket without the variables */
		g_assert_true(g_strcmp0(r.out, "no display\n") == 0 || g_strcmp0(r.out, "built\n") == 0);
		tlw_run_clear(&r);
	}
}

int
main(
	int     argc,
	char  **argv
){
	const TlwCompiler *list;
	guint n;
	guint i;

	g_test_init(&argc, &argv, NULL);
	list = tlw_test_compilers(&n);
	for (i = 0; i < n; i++) {
		g_autofree gchar *p1 = g_strdup_printf("/cli/%s/info", list[i].name);
		g_autofree gchar *p2 = g_strdup_printf("/cli/%s/usage", list[i].name);

		g_test_add_data_func(p1, &list[i], test_info_flags);
		g_test_add_data_func(p2, &list[i], test_usage_errors);
	}
	g_test_add_func("/cli/tallow/build", test_build);
	g_test_add_func("/cli/tallow/build-gir", test_build_gir);
	return g_test_run();
}
