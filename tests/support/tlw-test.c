/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-test.c - shared helpers for the tallow test suite.
 */

#include "tlw-test.h"

#include <string.h>
#include <gio/gio.h>

void
tlw_run_clear(
	TlwRun *r
){
	g_clear_pointer(&r->out, g_free);
	g_clear_pointer(&r->err, g_free);
}

/* the bytes of a pipe as a string; "" for none */
static gchar *
bytes_text(
	GBytes *b
){
	gsize len;
	const gchar *data;

	if (b == NULL)
		return g_strdup("");
	data = g_bytes_get_data(b, &len);
	return g_strndup(data != NULL ? data : "", len);
}

/*
 * tlw_test_run:
 * Spawn @argv under coreutils `timeout` (a hung compiler is a failed
 * test, not a hung suite), feed stdin and drain stdout/stderr through a
 * GSubprocess so large outputs cannot deadlock.
 */
void
tlw_test_run(
	const gchar * const *argv,
	const gchar         *cwd,
	const gchar         *stdin_text,
	guint                timeout_s,
	TlwRun              *r
){
	g_autoptr(GSubprocessLauncher) launcher = NULL;
	g_autoptr(GSubprocess) proc = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) full = NULL;
	g_autofree gchar *secs = NULL;
	g_autoptr(GBytes) in_bytes = NULL;
	g_autoptr(GBytes) out_bytes = NULL;
	g_autoptr(GBytes) err_bytes = NULL;
	guint i;
	gchar *err;

	memset(r, 0, sizeof(*r));
	secs = g_strdup_printf("%u", timeout_s);
	full = g_ptr_array_new();
	g_ptr_array_add(full, (gpointer)"timeout");
	g_ptr_array_add(full, (gpointer)"-k");
	g_ptr_array_add(full, (gpointer)"5");
	g_ptr_array_add(full, secs);
	for (i = 0; argv[i] != NULL; i++)
		g_ptr_array_add(full, (gpointer)argv[i]);
	g_ptr_array_add(full, NULL);
	launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDIN_PIPE |
		G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE);
	if (cwd != NULL)
		g_subprocess_launcher_set_cwd(launcher, cwd);
	proc = g_subprocess_launcher_spawnv(launcher, (const gchar * const *)full->pdata, &error);
	if (proc == NULL) {
		r->status = -1;
		r->out = g_strdup("");
		r->err = g_strdup(error->message);
		return;
	}
	/* bytes, not UTF-8: a diagnostic quotes source lines as they are */
	in_bytes = g_bytes_new_static(stdin_text != NULL ? stdin_text : "",
		stdin_text != NULL ? strlen(stdin_text) : 0);
	if (!g_subprocess_communicate(proc, in_bytes, NULL, &out_bytes, &err_bytes, &error)) {
		r->status = -1;
		r->out = bytes_text(out_bytes);
		err = bytes_text(err_bytes);
		r->err = g_strdup_printf("%s\n(communicate failed: %s)", err, error->message);
		g_free(err);
		return;
	}
	r->out = bytes_text(out_bytes);
	r->err = bytes_text(err_bytes);
	if (g_subprocess_get_if_exited(proc))
		r->status = g_subprocess_get_exit_status(proc);
	else if (g_subprocess_get_if_signaled(proc))
		r->status = 128 + g_subprocess_get_term_sig(proc);
	else
		r->status = -1;
}

gchar *
tlw_test_tmpdir(
	const gchar    *tag
){
	gchar *dir;
	g_autofree gchar *base = NULL;

	base = g_build_filename(TLW_TEST_OUTDIR, "tests", "tmp", NULL);
	g_mkdir_with_parents(base, 0755);
	dir = g_build_filename(base, tag, NULL);
	g_mkdir_with_parents(dir, 0755);
	return dir;
}

gchar *
tlw_test_read(
	const gchar    *path
){
	gchar *s;

	if (!g_file_get_contents(path, &s, NULL, NULL))
		return NULL;
	return s;
}

static gchar *
unified_diff(
	const gchar    *expected_path,
	const gchar    *actual
){
	g_autofree gchar *tmp = NULL;
	TlwRun r;
	const gchar *argv[6];
	gchar *res;

	tmp = g_build_filename(TLW_TEST_OUTDIR, "tests", "tmp", "actual.txt", NULL);
	g_file_set_contents_full(tmp, actual, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0644, NULL);
	argv[0] = "diff";
	argv[1] = "-u";
	argv[2] = expected_path;
	argv[3] = tmp;
	argv[4] = NULL;
	tlw_test_run(argv, NULL, NULL, 10, &r);
	res = g_strdup(r.out);
	tlw_run_clear(&r);
	return res;
}

void
tlw_test_golden(
	const gchar    *path,
	const gchar    *actual
){
	g_autofree gchar *expected = NULL;

	if (g_strcmp0(g_getenv("TLW_UPDATE_GOLDEN"), "1") == 0) {
		g_assert_true(g_file_set_contents_full(path, actual, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0644, NULL));
		return;
	}
	expected = tlw_test_read(path);
	if (expected == NULL) {
		g_test_message("missing golden %s (run with TLW_UPDATE_GOLDEN=1)", path);
		g_test_fail();
		return;
	}
	if (strcmp(expected, actual) != 0) {
		g_autofree gchar *d = unified_diff(path, actual);

		g_test_message("golden mismatch for %s:\n%s", path, d);
		g_test_fail();
	}
}

const TlwCompiler *
tlw_test_compilers(
	guint  *out_n
){
	static TlwCompiler list[2];
	static guint n = 0;
	static gboolean init = FALSE;

	if (!init) {
		const gchar *t;

		/* tallow0 was retired at 0.11.0: tallow is the compiler under test */
		t = g_getenv("TLW_TALLOW");
		if (t != NULL && g_file_test(t, G_FILE_TEST_IS_EXECUTABLE)) {
			list[n].name = "tallow";
			list[n].path = t;
			list[n].render_sub = TRUE;
			n++;
		}
		init = TRUE;
	}
	*out_n = n;
	return list;
}

void
tlw_test_render(
	const TlwCompiler  *c,
	const gchar        *tlw,
	const gchar        *cwd,
	const gchar        *out_c,
	TlwRun             *r
){
	tlw_test_render_flags(c, tlw, cwd, out_c, NULL, r);
}

void
tlw_test_render_flags(
	const TlwCompiler  *c,
	const gchar        *tlw,
	const gchar        *cwd,
	const gchar        *out_c,
	const gchar        *flags,
	TlwRun             *r
){
	g_autoptr(GPtrArray) argv = NULL;
	g_auto(GStrv) extra = NULL;
	g_autofree gchar *std = NULL;
	guint i;

	std = g_build_filename(TLW_TEST_SRCDIR, "std", NULL);
	argv = g_ptr_array_new();
	g_ptr_array_add(argv, (gpointer)c->path);
	if (c->render_sub)
		g_ptr_array_add(argv, (gpointer)(out_c != NULL ? "render" : "check"));
	g_ptr_array_add(argv, (gpointer)"--std");
	g_ptr_array_add(argv, std);
	g_ptr_array_add(argv, (gpointer)"--no-line");
	/* the case's own options, one per line */
	if (flags != NULL) {
		extra = g_strsplit(flags, "\n", -1);
		for (i = 0; extra[i] != NULL; i++) {
			g_strstrip(extra[i]);
			if (extra[i][0] != '\0')
				g_ptr_array_add(argv, extra[i]);
		}
	}
	if (out_c == NULL) {
		if (!c->render_sub)
			g_ptr_array_add(argv, (gpointer)"--check");
	} else {
		g_ptr_array_add(argv, (gpointer)"-o");
		g_ptr_array_add(argv, (gpointer)out_c);
	}
	g_ptr_array_add(argv, (gpointer)tlw);
	g_ptr_array_add(argv, NULL);
	tlw_test_run((const gchar * const *)argv->pdata, cwd, NULL, 60, r);
}

void
tlw_test_build_c(
	const gchar    *c_file,
	const gchar    *exe,
	TlwRun         *r
){
	tlw_test_build_c_pkgs(c_file, exe, NULL, r);
}

void
tlw_test_build_c_pkgs(
	const gchar    *c_file,
	const gchar    *exe,
	const gchar    *pkgs,
	TlwRun         *r
){
	g_autofree gchar *cmd = NULL;
	g_autofree gchar *extra = NULL;
	const gchar *argv[4];

	/* extra libraries (GIR cases) come from pkg-config. Their headers are
	 * system headers (-isystem): what a compiler says about GTK's own (they
	 * repeat typedefs, which clang reports in gnu89) is not ours to fix. The
	 * generated C and the runtime's headers keep every warning. */
	if (pkgs != NULL && *pkgs != '\0')
		extra = g_strdup_printf("$(pkg-config --cflags %s | sed -E 's/(^|[[:space:]])-I/\\1-isystem /g') "
			"$(pkg-config --libs %s)", pkgs, pkgs);
	else
		extra = g_strdup("");
	/* the flag strings come from the build; let the shell split them */
	cmd = g_strdup_printf("gcc %s -o '%s' '%s' %s %s", g_getenv("TLW_GEN_CFLAGS"), exe, c_file,
		g_getenv("TLW_GEN_LIBS"), extra);
	argv[0] = "/bin/sh";
	argv[1] = "-c";
	argv[2] = cmd;
	argv[3] = NULL;
	tlw_test_run(argv, NULL, NULL, 120, r);
}
