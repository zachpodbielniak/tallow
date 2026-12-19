/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * test-libtallow.c - libtallow: TallowCompiler and TallowModule.
 *
 * Checks, renders and loads programs through the library the way an
 * embedding host (cmacs) does: in process, from files and from source
 * text, with both backends (libgccjit when built with it, and gcc), and
 * through the load cache. Programs that print run in a trapped subprocess
 * so their output can be compared.
 */

#include "tallow.h"
#include "tlw-test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glib/gstdio.h>

static const gchar *hello_src =
	"fn answer(n: i64) -> i64 {\n"
	"\treturn n * 2;\n"
	"}\n"
	"\n"
	"fn main(args: [str]) -> int {\n"
	"\tprint(\"hello ${answer(21)} ${args.len()}\");\n"
	"\treturn 3;\n"
	"}\n";

/* #line directives map inline blocks back to the source */
static const gchar *inline_src =
	"fn seven() -> i64 = inline c () -> i64 {\n"
	"\treturn 7;\n"
	"}\n"
	"\n"
	"fn main() {\n"
	"\tprint(\"${seven()}\");\n"
	"}\n";

static const gchar *broken_src =
	"fn main() {\n"
	"\tprint(nope);\n"
	"}\n";

/*
 * The host exports a function named like the program's (the test binary
 * links with -rdynamic): a loaded module must still call its own.
 */
gint64 answer(gint64 n);

gint64
answer(
	gint64  n
){
	return -n;
}

/* removes PATH and everything under it (a test's own scratch directory) */
static void
remove_tree(
	const gchar    *path
){
	g_autoptr(GDir) d = NULL;
	const gchar *name;

	d = g_dir_open(path, 0, NULL);
	if (d != NULL) {
		while ((name = g_dir_read_name(d)) != NULL) {
			g_autofree gchar *child = g_build_filename(path, name, NULL);

			if (g_file_test(child, G_FILE_TEST_IS_DIR) && !g_file_test(child, G_FILE_TEST_IS_SYMLINK))
				remove_tree(child);
			else
				g_unlink(child);
		}
	}
	g_rmdir(path);
}

/*
 * A compiler whose cache lives in a directory under the build tree,
 * emptied by the parent test (a trapped child keeps what the parent made).
 */
static TallowCompiler *
new_compiler(
	const gchar    *tag
){
	TallowCompiler *c;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *std = NULL;

	c = tallow_compiler_new();
	dir = tlw_test_tmpdir(tag);
	if (!g_test_subprocess()) {
		remove_tree(dir);
		g_mkdir_with_parents(dir, 0755);
	}
	tallow_compiler_set_cache_dir(c, dir);
	std = g_build_filename(TLW_TEST_SRCDIR, "std", NULL);
	tallow_compiler_set_std_dir(c, std);
	return c;
}

static void
test_check(
	void
){
	g_autoptr(TallowCompiler) c = NULL;
	g_autoptr(GError) error = NULL;
	GPtrArray *diags;
	TallowDiagnostic *d;

	c = new_compiler("lib-check");
	g_assert_true(tallow_compiler_check_source(c, "hello.tlw", hello_src, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(tallow_compiler_get_diagnostics(c)->len, ==, 0);
	g_assert_cmpstr(tallow_compiler_get_report(c), ==, "");

	/* errors: FAILED with the report, and structured diagnostics */
	g_assert_false(tallow_compiler_check_source(c, "broken.tlw", broken_src, &error));
	g_assert_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_FAILED);
	g_assert_nonnull(strstr(error->message, "E0301"));
	diags = tallow_compiler_get_diagnostics(c);
	g_assert_cmpuint(diags->len, ==, 1);
	d = (TallowDiagnostic *)g_ptr_array_index(diags, 0);
	g_assert_cmpstr(d->file, ==, "broken.tlw");
	g_assert_cmpint(d->line, ==, 2);
	g_assert_cmpint(d->col, ==, 8);
	g_assert_cmpstr(d->code, ==, "E0301");
	g_assert_nonnull(strstr(tallow_compiler_get_report(c), "broken.tlw:2:8: error[E0301]"));

	/* boxed copy */
	{
		g_autoptr(TallowDiagnostic) copy = tallow_diagnostic_copy(d);

		g_assert_cmpstr(copy->message, ==, d->message);
		g_assert_true(copy->message != d->message);
	}
}

static void
test_check_file(
	void
){
	g_autoptr(TallowCompiler) c = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *hello = NULL;
	g_autofree gchar *path = NULL;

	c = new_compiler("lib-check-file");
	hello = g_build_filename(TLW_TEST_SRCDIR, "tests", "corpus", "run", "hello.tlw", NULL);
	g_assert_true(tallow_compiler_check_file(c, hello, &error));
	g_assert_no_error(error);

	/* a missing file is a diagnostic, not a crash */
	path = g_build_filename(TLW_TEST_SRCDIR, "tests", "no-such-file.tlw", NULL);
	g_assert_false(tallow_compiler_check_file(c, path, &error));
	g_assert_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_FAILED);
}

static void
test_render(
	void
){
	g_autoptr(TallowCompiler) c = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *with_lines = NULL;
	g_autofree gchar *plain = NULL;

	c = new_compiler("lib-render");
	plain = tallow_compiler_render_source(c, "hello.tlw", hello_src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(strstr(plain, "\nanswer(\n"));
	g_assert_nonnull(strstr(tallow_compiler_get_header(c), "answer("));
	g_clear_pointer(&plain, g_free);

	with_lines = tallow_compiler_render_source(c, "inline.tlw", inline_src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(strstr(with_lines, "#line 1 \"inline.tlw\""));

	tallow_compiler_set_line_directives(c, FALSE);
	g_assert_false(tallow_compiler_get_line_directives(c));
	plain = tallow_compiler_render_source(c, "inline.tlw", inline_src, &error);
	g_assert_no_error(error);
	g_assert_null(strstr(plain, "#line"));

	g_assert_null(tallow_compiler_render_source(c, "broken.tlw", broken_src, &error));
	g_assert_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_FAILED);
}

/*
 * test_overflow_checks:
 *
 * a loaded program panics on signed overflow (0.39) unless the compiler's
 * overflow-checks is off, where it wraps; the rendered C has neither.
 */
static void
test_overflow_checks(
	void
){
	static const gchar *const src = "fn next(n: i64) -> i64 {\n\treturn n + 1;\n}\n";
	g_autoptr(TallowCompiler) c = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(TallowModule) m = NULL;
	g_autofree gchar *text = NULL;
	gint64 (*next)(gint64 n);

	c = new_compiler("lib-overflow");
	g_assert_true(tallow_compiler_get_overflow_checks(c));
	text = tallow_compiler_render_source(c, "next.tlw", src, &error);
	g_assert_no_error(error);
	g_assert_null(strstr(text, "tlw_trap"));
	if (g_test_subprocess()) {
		m = tallow_compiler_load_source(c, "next.tlw", src, &error);
		g_assert_no_error(error);
		next = (gint64 (*)(gint64))tallow_module_lookup(m, "next");
	g_assert_nonnull(next);
		next(G_MAXINT64);
		return;
	}
	g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_failed();
	g_test_trap_assert_stderr("*integer overflow: 9223372036854775807 + 1 (next.tlw:2)*");
	tallow_compiler_set_overflow_checks(c, FALSE);
	m = tallow_compiler_load_source(c, "next.tlw", src, &error);
	g_assert_no_error(error);
	next = (gint64 (*)(gint64))tallow_module_lookup(m, "next");
	g_assert_nonnull(next);
	g_assert_cmpint(next(G_MAXINT64), ==, G_MININT64);
}

static void
test_properties(
	void
){
	g_autoptr(TallowCompiler) c = NULL;
	g_autofree gchar *std = NULL;
	g_autofree gchar *cache = NULL;
	TallowBackend backend;

	c = tallow_compiler_new();
	g_object_set(c, "std-dir", "/tmp/elsewhere", "backend", TALLOW_BACKEND_GCC, NULL);
	g_object_get(c, "std-dir", &std, "backend", &backend, "cache-dir", &cache, NULL);
	g_assert_cmpstr(std, ==, "/tmp/elsewhere");
	g_assert_cmpint(backend, ==, TALLOW_BACKEND_GCC);
	g_assert_true(g_str_has_suffix(cache, "/tallow/jit"));

	/* NULL restores the defaults */
	tallow_compiler_set_std_dir(c, NULL);
	g_assert_true(g_str_has_suffix(tallow_compiler_get_std_dir(c), "std"));
}

/* load hello with BACKEND and run it in a subprocess; checks the cache */
static void
load_and_run(
	TallowBackend   backend,
	const gchar    *tag
){
	g_autoptr(TallowCompiler) c = NULL;
	g_autoptr(TallowModule) m = NULL;
	g_autoptr(TallowModule) again = NULL;
	g_autoptr(GError) error = NULL;
	gint64 (*answer_fn)(gint64);

	c = new_compiler(tag);
	tallow_compiler_set_backend(c, backend);
	if (g_test_subprocess()) {
		g_autoptr(GPtrArray) args = g_ptr_array_new();
		gint status;

		g_ptr_array_add(args, (gpointer)"a");
		g_ptr_array_add(args, (gpointer)"b");
		m = tallow_compiler_load_source(c, "hello.tlw", hello_src, &error);
		g_assert_no_error(error);
		status = tallow_module_run_main(m, args, &error);
		g_assert_no_error(error);
		fflush(stdout);
		exit(status == 3 ? 0 : 1);
	}
	m = tallow_compiler_load_source(c, "hello.tlw", hello_src, &error);
	g_assert_no_error(error);
	g_assert_nonnull(m);
	g_assert_false(tallow_module_get_from_cache(m));
	g_assert_true(g_str_has_suffix(tallow_module_get_path(m), "/module.so"));
	g_assert_true(tallow_module_has_main(m));

	/* a plain C call into the program */
	answer_fn = (gint64 (*)(gint64))tallow_module_lookup(m, "answer");
	g_assert_nonnull(answer_fn);
	g_assert_cmpint(answer_fn(5), ==, 10);
	g_assert_null(tallow_module_lookup(m, "no_such_symbol"));

	/* the same C again comes from the cache */
	again = tallow_compiler_load_source(c, "hello.tlw", hello_src, &error);
	g_assert_no_error(error);
	g_assert_true(tallow_module_get_from_cache(again));
	g_assert_cmpstr(tallow_module_get_path(again), ==, tallow_module_get_path(m));

	/* main, with its output and status (the child loads from the cache) */
	g_test_trap_subprocess(NULL, 60 * G_USEC_PER_SEC, G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_passed();
	g_test_trap_assert_stdout("hello 42 3\n");
}

static void
test_load_gcc(
	void
){
	load_and_run(TALLOW_BACKEND_GCC, "lib-load-gcc");
}

static void
test_load_gccjit(
	void
){
	if (!tallow_compiler_have_gccjit()) {
		g_test_skip("libtallow was built without libgccjit");
		return;
	}
	load_and_run(TALLOW_BACKEND_GCCJIT, "lib-load-gccjit");
}

static void
test_load_errors(
	void
){
	g_autoptr(TallowCompiler) c = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(TallowModule) m = NULL;
	g_autoptr(TallowModule) lib = NULL;

	c = new_compiler("lib-load-errors");
	m = tallow_compiler_load_source(c, "broken.tlw", broken_src, &error);
	g_assert_null(m);
	g_assert_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_FAILED);
	g_clear_error(&error);

	/* a program without main loads, but run_main reports it */
	tallow_compiler_set_backend(c, TALLOW_BACKEND_GCC);
	lib = tallow_compiler_load_source(c, "lib.tlw", "fn twice(n: i64) -> i64 {\n\treturn n + n;\n}\n", &error);
	g_assert_no_error(error);
	g_assert_false(tallow_module_has_main(lib));
	g_assert_cmpint(tallow_module_run_main(lib, NULL, &error), ==, -1);
	g_assert_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_LOAD);
}

/* C the toolchain rejects (an inline c block) is a TOOLCHAIN error on both backends */
static void
test_toolchain_error(
	void
){
	static const gchar *bad_c =
		"fn bad() -> i64 = inline c () -> i64 {\n"
		"\treturn no_such_c_identifier;\n"
		"}\n"
		"\n"
		"fn main() {\n"
		"\tprint(\"${bad()}\");\n"
		"}\n";
	static const TallowBackend backends[] = { TALLOW_BACKEND_GCC, TALLOW_BACKEND_GCCJIT };
	gsize i;

	/* in a child: libgccjit's gcc writes the C error to stderr, kept out of the log */
	if (!g_test_subprocess()) {
		g_test_trap_subprocess(NULL, 120 * G_USEC_PER_SEC, G_TEST_SUBPROCESS_DEFAULT);
		g_test_trap_assert_passed();
		return;
	}
	for (i = 0; i < G_N_ELEMENTS(backends); i++) {
		g_autoptr(TallowCompiler) c = NULL;
		g_autoptr(TallowModule) m = NULL;
		g_autoptr(GError) error = NULL;

		if (backends[i] == TALLOW_BACKEND_GCCJIT && !tallow_compiler_have_gccjit())
			continue;
		c = new_compiler(i == 0 ? "lib-bad-gcc" : "lib-bad-gccjit");
		tallow_compiler_set_backend(c, backends[i]);
		m = tallow_compiler_load_source(c, "bad.tlw", bad_c, &error);
		g_assert_null(m);
		g_assert_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_TOOLCHAIN);
		g_assert_nonnull(strstr(error->message, backends[i] == TALLOW_BACKEND_GCC ? "no_such_c_identifier" : "libgccjit"));
	}
}

static void
test_load_file(
	void
){
	g_autoptr(TallowCompiler) c = NULL;
	g_autoptr(TallowModule) m = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;

	c = new_compiler("lib-load-file");
	path = g_build_filename(TLW_TEST_SRCDIR, "tests", "corpus", "run", "hello.tlw", NULL);
	m = tallow_compiler_load_file(c, path, &error);
	g_assert_no_error(error);
	if (g_test_subprocess()) {
		tallow_module_run_main(m, NULL, &error);
		fflush(stdout);
		exit(0);
	}
	g_test_trap_subprocess(NULL, 60 * G_USEC_PER_SEC, G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_passed();
	g_test_trap_assert_stdout("hello, world\n");
}

/* ---- hot reload (0.21) ---- */

/*
 * A reloadable program in two versions: v2 changes what label() returns
 * and how step() counts, but not the layout of Tally, so a Tally made by
 * v1 keeps its count under v2.
 */
static const gchar *reload_v1 =
	"@gtype(final)\n"
	"struct Tally {\n"
	"\t@prop n: i64,\n"
	"}\n"
	"\n"
	"fn make() -> own Tally {\n"
	"\treturn Tally { n = 0 };\n"
	"}\n"
	"\n"
	"fn step(t: Tally) -> i64 {\n"
	"\tt.n = t.n + 1;\n"
	"\treturn t.n;\n"
	"}\n"
	"\n"
	"fn label() -> own str {\n"
	"\treturn \"v1\";\n"
	"}\n";

static const gchar *reload_v2 =
	"@gtype(final)\n"
	"struct Tally {\n"
	"\t@prop n: i64,\n"
	"}\n"
	"\n"
	"fn make() -> own Tally {\n"
	"\treturn Tally { n = 100 };\n"
	"}\n"
	"\n"
	"fn step(t: Tally) -> i64 {\n"
	"\tt.n = t.n + 10;\n"
	"\treturn t.n;\n"
	"}\n"
	"\n"
	"fn label() -> own str {\n"
	"\treturn \"v2 ${step_twice()}\";\n"
	"}\n"
	"\n"
	"fn step_twice() -> i64 {\n"
	"\treturn 2;\n"
	"}\n";

typedef GObject *(*MakeFn)(void);
typedef gint64 (*StepFn)(GObject *t);
typedef gchar *(*LabelFn)(void);

/* what the reload signals saw */
typedef struct
{
	guint       reloaded;
	guint       generation;
	guint       failed;
	gint        code;
} ReloadSeen;

static void
seen_reloaded(
	TallowModule   *m,
	guint           generation,
	gpointer        data
){
	ReloadSeen *s;

	(void)m;
	s = data;
	s->reloaded++;
	s->generation = generation;
}

static void
seen_failed(
	TallowModule   *m,
	GError         *error,
	gpointer        data
){
	ReloadSeen *s;

	(void)m;
	s = data;
	s->failed++;
	s->code = error->code;
}

static gboolean
flag_timeout(
	gpointer    data
){
	*(gboolean *)data = TRUE;
	return G_SOURCE_REMOVE;
}

/* iterate the default context until @s saw @want reloads (or 30 s pass) */
static void
wait_reloaded(
	ReloadSeen *s,
	guint       want
){
	gboolean expired;
	guint id;

	expired = FALSE;
	id = g_timeout_add_seconds(30, flag_timeout, &expired);
	while (s->reloaded < want && !expired)
		g_main_context_iteration(NULL, TRUE);
	if (!expired)
		g_source_remove(id);
	g_assert_cmpuint(s->reloaded, ==, want);
}

static gchar *
call_label(
	LabelFn     fn
){
	return fn();
}

/*
 * Load v1, make an instance, reload with v2: the pointers looked up from
 * v1 now run v2's code, the instance keeps its state, and v2 adopts the
 * GType v1 registered.
 */
static void
test_reload(
	void
){
	g_autoptr(TallowCompiler) c = NULL;
	g_autoptr(TallowModule) m = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GObject) t = NULL;
	g_autoptr(GObject) t2 = NULL;
	g_autofree gchar *l1 = NULL;
	g_autofree gchar *l2 = NULL;
	g_autofree gchar *l3 = NULL;
	MakeFn make;
	StepFn step;
	LabelFn label;
	ReloadSeen seen = { 0, 0, 0, 0 };
	gboolean reloadable;

	c = new_compiler("lib-reload");
	tallow_compiler_set_reloadable(c, TRUE);
	m = tallow_compiler_load_source(c, "tally.tlw", reload_v1, &error);
	g_assert_no_error(error);
	g_object_get(m, "reloadable", &reloadable, NULL);
	g_assert_true(reloadable);
	g_assert_cmpuint(tallow_module_get_generation(m), ==, 0);
	g_assert_nonnull(tallow_module_lookup(m, "tlw_reload_info"));
	g_signal_connect(m, "reloaded", G_CALLBACK(seen_reloaded), &seen);
	g_signal_connect(m, "reload-failed", G_CALLBACK(seen_failed), &seen);

	/* v1: an instance with some state */
	make = (MakeFn)tallow_module_lookup(m, "make");
	step = (StepFn)tallow_module_lookup(m, "step");
	label = (LabelFn)tallow_module_lookup(m, "label");
	g_assert_nonnull(make);
	g_assert_nonnull(step);
	g_assert_nonnull(label);
	t = make();
	g_assert_cmpint(step(t), ==, 1);
	g_assert_cmpint(step(t), ==, 2);
	l1 = call_label(label);
	g_assert_cmpstr(l1, ==, "v1");

	/* accepted, but swapped only at the next main-loop iteration */
	g_assert_true(tallow_module_reload(m, reload_v2, &error));
	g_assert_no_error(error);
	g_assert_cmpint(step(t), ==, 3);
	wait_reloaded(&seen, 1);
	g_assert_cmpuint(seen.generation, ==, 1);
	g_assert_cmpuint(tallow_module_get_generation(m), ==, 1);
	g_assert_cmpuint(seen.failed, ==, 0);

	/* v1's pointers run v2's code; the instance kept its count */
	l2 = call_label(label);
	g_assert_cmpstr(l2, ==, "v2 2");
	g_assert_cmpint(step(t), ==, 13);
	/* v2 made its instances with the type v1 registered */
	t2 = ((MakeFn)tallow_module_lookup(m, "make"))();
	g_assert_cmpuint(G_OBJECT_TYPE(t2), ==, G_OBJECT_TYPE(t));
	g_assert_cmpint(((StepFn)tallow_module_lookup(m, "step"))(t2), ==, 110);

	/* back to v1: the same shared object again, its own code again */
	g_assert_true(tallow_module_reload(m, reload_v1, &error));
	g_assert_no_error(error);
	wait_reloaded(&seen, 2);
	l3 = call_label(label);
	g_assert_cmpstr(l3, ==, "v1");
	g_assert_cmpint(step(t), ==, 14);
}

/*
 * Refusals keep the running code: a changed @gtype layout, a program with
 * errors, and a module that was not built reloadable.
 */
static void
test_reload_refused(
	void
){
	g_autoptr(TallowCompiler) c = NULL;
	g_autoptr(TallowModule) m = NULL;
	g_autoptr(TallowModule) plain = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GObject) g = NULL;
	g_autofree gchar *grown = NULL;
	g_autofree gchar *l = NULL;
	ReloadSeen seen = { 0, 0, 0, 0 };
	const gchar *gauge =
		"@gtype(final)\n"
		"struct Gauge {\n"
		"\t@prop level: i64,\n"
		"}\n"
		"\n"
		"fn make() -> own Gauge {\n"
		"\treturn Gauge { level = 7 };\n"
		"}\n"
		"\n"
		"fn label() -> own str {\n"
		"\treturn \"old\";\n"
		"}\n";
	GString *s;

	c = new_compiler("lib-reload-refused");
	tallow_compiler_set_reloadable(c, TRUE);
	m = tallow_compiler_load_source(c, "gauge.tlw", gauge, &error);
	g_assert_no_error(error);
	g_signal_connect(m, "reloaded", G_CALLBACK(seen_reloaded), &seen);
	g_signal_connect(m, "reload-failed", G_CALLBACK(seen_failed), &seen);
	g = ((MakeFn)tallow_module_lookup(m, "make"))();

	/* a field more: the registered Gauge cannot change, nothing swaps */
	s = g_string_new(gauge);
	g_string_replace(s, "\t@prop level: i64,\n", "\t@prop level: i64,\n\tmax: i64,\n", 1);
	g_string_replace(s, "Gauge { level = 7 }", "Gauge { level = 7, max = 9 }", 1);
	g_string_replace(s, "\"old\"", "\"new\"", 1);
	grown = g_string_free(s, FALSE);
	g_assert_false(tallow_module_reload(m, grown, &error));
	g_assert_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_RELOAD);
	g_assert_nonnull(strstr(error->message, "Gauge"));
	g_assert_nonnull(strstr(error->message, "max: gint64"));
	g_clear_error(&error);
	g_assert_cmpuint(seen.failed, ==, 1);
	g_assert_cmpint(seen.code, ==, TALLOW_COMPILER_ERROR_RELOAD);
	while (g_main_context_iteration(NULL, FALSE))
		;
	g_assert_cmpuint(seen.reloaded, ==, 0);
	g_assert_cmpuint(tallow_module_get_generation(m), ==, 0);
	l = ((LabelFn)tallow_module_lookup(m, "label"))();
	g_assert_cmpstr(l, ==, "old");

	/* a program with errors: the diagnostics, and the old code */
	g_assert_false(tallow_module_reload(m, broken_src, &error));
	g_assert_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_FAILED);
	g_assert_nonnull(strstr(error->message, "E0"));
	g_clear_error(&error);
	g_assert_cmpuint(seen.failed, ==, 2);

	/* a module built without the reloadable form */
	tallow_compiler_set_reloadable(c, FALSE);
	plain = tallow_compiler_load_source(c, "plain.tlw", "fn one() -> i64 {\n\treturn 1;\n}\n", &error);
	g_assert_no_error(error);
	g_assert_false(tallow_module_get_reloadable(plain));
	g_assert_null(tallow_module_lookup(plain, "tlw_reload_info"));
	g_assert_false(tallow_module_reload(plain, NULL, &error));
	g_assert_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_RELOAD);
	g_clear_error(&error);
	g_assert_false(tallow_module_watch(plain, &error));
	g_assert_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_RELOAD);
}

/*
 * tallow_module_watch(): editing the file (and an import) on disk reloads
 * the module on the main loop.
 */
static void
test_reload_watch(
	void
){
	g_autoptr(TallowCompiler) c = NULL;
	g_autoptr(TallowModule) m = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *main_path = NULL;
	g_autofree gchar *lib_path = NULL;
	g_autofree gchar *l1 = NULL;
	g_autofree gchar *l2 = NULL;
	g_autofree gchar *l3 = NULL;
	LabelFn label;
	ReloadSeen seen = { 0, 0, 0, 0 };
	GPtrArray *sources;
	guint i;
	gboolean has_lib;

	dir = tlw_test_tmpdir("lib-reload-watch-src");
	remove_tree(dir);
	g_mkdir_with_parents(dir, 0755);
	main_path = g_build_filename(dir, "app.tlw", NULL);
	lib_path = g_build_filename(dir, "words.tlw", NULL);
	g_assert_true(g_file_set_contents(lib_path, "module words;\n\nfn word() -> own str {\n\treturn \"one\";\n}\n", -1, NULL));
	g_assert_true(g_file_set_contents(main_path,
		"import words;\n\nfn label() -> own str {\n\treturn \"a ${words.word()}\";\n}\n", -1, NULL));

	c = new_compiler("lib-reload-watch");
	tallow_compiler_set_reloadable(c, TRUE);
	tallow_compiler_add_include_dir(c, dir);
	m = tallow_compiler_load_file(c, main_path, &error);
	g_assert_no_error(error);
	sources = tallow_module_get_sources(m);
	has_lib = FALSE;
	for (i = 0; i < sources->len; i++)
		if (g_str_has_suffix((const gchar *)g_ptr_array_index(sources, i), "words.tlw"))
			has_lib = TRUE;
	g_assert_true(has_lib);
	g_signal_connect(m, "reloaded", G_CALLBACK(seen_reloaded), &seen);
	g_signal_connect(m, "reload-failed", G_CALLBACK(seen_failed), &seen);
	g_assert_true(tallow_module_watch(m, &error));
	g_assert_no_error(error);
	label = (LabelFn)tallow_module_lookup(m, "label");
	l1 = call_label(label);
	g_assert_cmpstr(l1, ==, "a one");

	/* the root file */
	g_assert_true(g_file_set_contents(main_path,
		"import words;\n\nfn label() -> own str {\n\treturn \"b ${words.word()}\";\n}\n", -1, NULL));
	wait_reloaded(&seen, 1);
	l2 = call_label(label);
	g_assert_cmpstr(l2, ==, "b one");

	/* an import */
	g_assert_true(g_file_set_contents(lib_path, "module words;\n\nfn word() -> own str {\n\treturn \"two\";\n}\n", -1, NULL));
	wait_reloaded(&seen, 2);
	l3 = call_label(label);
	g_assert_cmpstr(l3, ==, "b two");
	g_assert_cmpuint(seen.failed, ==, 0);
	tallow_module_unwatch(m);
}

/* ---- the reload state: @state and @migrate (0.29) ---- */

/*
 * v1 of a program with a reload state: bump() counts in State.count and
 * returns it; tag() names the build.
 */
static const gchar *state_v1 =
	"@state\n"
	"struct State {\n"
	"\tcount: i64,\n"
	"}\n"
	"\n"
	"fn state_init() -> own State {\n"
	"\treturn State { count = 0 };\n"
	"}\n"
	"\n"
	"fn bump() -> i64 {\n"
	"\tlet s = state_get();\n"
	"\ts.count += 1;\n"
	"\treturn s.count;\n"
	"}\n"
	"\n"
	"fn tag() -> own str {\n"
	"\treturn \"v1\";\n"
	"}\n";

/*
 * v2: the state has another layout (a renamed, scaled count and a note);
 * MIGRATE is the @migrate function (or nothing), OLD the earlier layout it
 * declares.
 */
static gchar *
state_v2(
	const gchar    *old,
	const gchar    *migrate
){
	return g_strdup_printf(
		"@state\n"
		"struct State {\n"
		"\ttotal: i64,\n"
		"\tnote: own str,\n"
		"}\n"
		"\n"
		"%s\n"
		"%s\n"
		"fn state_init() -> own State {\n"
		"\treturn State { total = 0, note = \"fresh\" };\n"
		"}\n"
		"\n"
		"fn bump() -> i64 {\n"
		"\tlet s = state_get();\n"
		"\ts.total += 1;\n"
		"\treturn s.total;\n"
		"}\n"
		"\n"
		"fn tag() -> own str {\n"
		"\treturn \"v2 ${state_get().note}\";\n"
		"}\n", old, migrate);
}

/* the earlier layout, declared again under another name */
static const gchar *state_old_v1 = "struct StateV1 {\n\tcount: i64,\n}\n";

/* what ::state-migrated saw */
typedef struct
{
	guint       migrated;
	guint       generation;
	gchar      *migration;
} MigrateSeen;

static void
seen_migrated(
	TallowModule   *m,
	guint           generation,
	const gchar    *migration,
	gpointer        data
){
	MigrateSeen *s;

	(void)m;
	s = data;
	s->migrated++;
	s->generation = generation;
	g_free(s->migration);
	s->migration = g_strdup(migration);
}

typedef gint64 (*BumpFn)(void);

/* the module's reload signals, counted */
static TallowModule *
load_state_v1(
	const gchar    *tag,
	ReloadSeen     *seen
){
	g_autoptr(TallowCompiler) c = NULL;
	g_autoptr(GError) error = NULL;
	TallowModule *m;

	c = new_compiler(tag);
	tallow_compiler_set_reloadable(c, TRUE);
	m = tallow_compiler_load_source(c, "counter.tlw", state_v1, &error);
	g_assert_no_error(error);
	g_signal_connect(m, "reloaded", G_CALLBACK(seen_reloaded), seen);
	g_signal_connect(m, "reload-failed", G_CALLBACK(seen_failed), seen);
	return m;
}

/* iterate the default context until it has nothing more to do */
static void
drain_context(
	void
){
	while (g_main_context_iteration(NULL, FALSE))
		;
}

/*
 * A layout change with a @migrate function: the state made by v1 is
 * migrated (its values carry over, transformed) and v1's pointers run v2
 * on it; ::state-migrated names the function. A same-layout reload after
 * that keeps the state as it is.
 */
static void
test_reload_migrate(
	void
){
	g_autoptr(TallowModule) m = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *v2 = NULL;
	g_autofree gchar *v3 = NULL;
	g_autofree gchar *t = NULL;
	g_autofree gchar *t3 = NULL;
	ReloadSeen seen = { 0, 0, 0, 0 };
	MigrateSeen mig = { 0, 0, NULL };
	BumpFn bump;
	LabelFn tag;
	GString *s;

	m = load_state_v1("lib-reload-migrate", &seen);
	g_signal_connect(m, "state-migrated", G_CALLBACK(seen_migrated), &mig);
	bump = (BumpFn)tallow_module_lookup(m, "bump");
	tag = (LabelFn)tallow_module_lookup(m, "tag");
	g_assert_nonnull(bump);
	g_assert_cmpint(bump(), ==, 1);
	g_assert_cmpint(bump(), ==, 2);
	g_assert_cmpint(bump(), ==, 3);

	v2 = state_v2(state_old_v1,
		"@migrate\n"
		"pure fn migrate(old: own StateV1) -> own State {\n"
		"\treturn State { total = old.count * 100, note = \"from ${old.count}\" };\n"
		"}\n");
	g_assert_true(tallow_module_reload(m, v2, &error));
	g_assert_no_error(error);
	wait_reloaded(&seen, 1);
	g_assert_cmpuint(seen.failed, ==, 0);
	g_assert_cmpuint(mig.migrated, ==, 1);
	g_assert_cmpuint(mig.generation, ==, 1);
	g_assert_cmpstr(mig.migration, ==, "migrate");

	/* v1's pointers run v2 on the migrated state */
	g_assert_cmpint(bump(), ==, 301);
	t = tag();
	g_assert_cmpstr(t, ==, "v2 from 3");

	/* the same layout again: kept as it is, nothing migrated */
	s = g_string_new(v2);
	g_string_replace(s, "\"v2 ", "\"v3 ", 1);
	v3 = g_string_free(s, FALSE);
	g_assert_true(tallow_module_reload(m, v3, &error));
	g_assert_no_error(error);
	wait_reloaded(&seen, 2);
	g_assert_cmpuint(mig.migrated, ==, 1);
	g_assert_cmpint(bump(), ==, 302);
	t3 = tag();
	g_assert_cmpstr(t3, ==, "v3 from 3");
	g_free(mig.migration);
}

/*
 * Refusals of a layout change keep the old code and state: no @migrate
 * function (the message quotes the running declaration and says what to
 * write), and one for another layout (the message lists it). A state
 * not made yet needs no migration.
 */
static void
test_reload_migrate_refused(
	void
){
	g_autoptr(TallowModule) m = NULL;
	g_autoptr(TallowModule) fresh = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *none = NULL;
	g_autofree gchar *other = NULL;
	g_autofree gchar *t = NULL;
	ReloadSeen seen = { 0, 0, 0, 0 };
	ReloadSeen seen_fresh = { 0, 0, 0, 0 };
	BumpFn bump;
	LabelFn tag;

	m = load_state_v1("lib-reload-migrate-refused", &seen);
	bump = (BumpFn)tallow_module_lookup(m, "bump");
	tag = (LabelFn)tallow_module_lookup(m, "tag");
	g_assert_cmpint(bump(), ==, 1);

	/* no @migrate: refused, with what to write */
	none = state_v2("", "");
	g_assert_false(tallow_module_reload(m, none, &error));
	g_assert_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_RELOAD);
	g_assert_nonnull(strstr(error->message, "no @migrate function"));
	g_assert_nonnull(strstr(error->message, "running: struct { count: i64; }"));
	g_assert_nonnull(strstr(error->message, "struct State {\n\t\tcount: i64,\n\t}"));
	g_assert_nonnull(strstr(error->message, "pure fn migrate(old: own StateV1) -> own State"));
	g_clear_error(&error);
	g_assert_cmpuint(seen.failed, ==, 1);

	/* a @migrate function for another layout: refused, the layouts named */
	other = state_v2("struct StateV0 {\n\tcount: i64,\n\tmax: i64,\n}\n",
		"@migrate\n"
		"pure fn from_v0(old: own StateV0) -> own State {\n"
		"\treturn State { total = old.max, note = \"v0\" };\n"
		"}\n");
	g_assert_false(tallow_module_reload(m, other, &error));
	g_assert_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_RELOAD);
	g_assert_nonnull(strstr(error->message, "the new build migrates from:"));
	g_assert_nonnull(strstr(error->message, "from_v0: struct { count: i64; max: i64; }"));
	g_clear_error(&error);
	drain_context();
	g_assert_cmpuint(seen.reloaded, ==, 0);
	g_assert_cmpuint(tallow_module_get_generation(m), ==, 0);

	/* the old code and state run on */
	g_assert_cmpint(bump(), ==, 2);
	t = tag();
	g_assert_cmpstr(t, ==, "v1");

	/* a module that never made its state takes the new layout as is */
	fresh = load_state_v1("lib-reload-migrate-fresh", &seen_fresh);
	g_assert_true(tallow_module_reload(fresh, none, &error));
	g_assert_no_error(error);
	wait_reloaded(&seen_fresh, 1);
	g_assert_cmpint(((BumpFn)tallow_module_lookup(fresh, "bump"))(), ==, 1);
}

/*
 * A @migrate function that fails (`fail`) or panics is tried on a copy of
 * the state in a child process: the reload is refused at the swap with
 * ::reload-failed, nothing is swapped, and the old code and state run on.
 */
static void
test_reload_migrate_fails(
	void
){
	g_autoptr(TallowModule) m = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *failing = NULL;
	g_autofree gchar *panicking = NULL;
	g_autofree gchar *t = NULL;
	ReloadSeen seen = { 0, 0, 0, 0 };
	BumpFn bump;
	LabelFn tag;

	m = load_state_v1("lib-reload-migrate-fails", &seen);
	bump = (BumpFn)tallow_module_lookup(m, "bump");
	tag = (LabelFn)tallow_module_lookup(m, "tag");
	g_assert_cmpint(bump(), ==, 1);
	g_assert_cmpint(bump(), ==, 2);

	/* a fallible migration that fails */
	failing = state_v2(state_old_v1,
		"@migrate\n"
		"pure fn migrate(old: own StateV1) -> own State ! GError {\n"
		"\tif old.count > 1 {\n"
		"\t\tfail(\"count ${old.count} is too big\");\n"
		"\t}\n"
		"\treturn State { total = old.count, note = \"ok\" };\n"
		"}\n");
	g_assert_true(tallow_module_reload(m, failing, &error));
	g_assert_no_error(error);
	drain_context();
	g_assert_cmpuint(seen.failed, ==, 1);
	g_assert_cmpint(seen.code, ==, TALLOW_COMPILER_ERROR_RELOAD);
	g_assert_cmpuint(seen.reloaded, ==, 0);
	g_assert_cmpuint(tallow_module_get_generation(m), ==, 0);
	g_assert_cmpint(bump(), ==, 3);

	/* a migration that panics (in the child: the host lives on) */
	panicking = state_v2(state_old_v1,
		"@migrate\n"
		"pure fn migrate(old: own StateV1) -> own State {\n"
		"\tif old.count > 1 {\n"
		"\t\tpanic(\"cannot migrate ${old.count}\");\n"
		"\t}\n"
		"\treturn State { total = old.count, note = \"ok\" };\n"
		"}\n");
	g_assert_true(tallow_module_reload(m, panicking, &error));
	g_assert_no_error(error);
	drain_context();
	g_assert_cmpuint(seen.failed, ==, 2);
	g_assert_cmpuint(seen.reloaded, ==, 0);
	g_assert_cmpuint(tallow_module_get_generation(m), ==, 0);

	/* the old code and the old state, untouched */
	g_assert_cmpint(bump(), ==, 4);
	t = tag();
	g_assert_cmpstr(t, ==, "v1");
}

/*
 * regression (0.18): a program that declares capabilities, run in process,
 * does not sandbox its host: the host still reads /etc/passwd after it
 */
static void
test_run_main_caps(
	void
){
	g_autoptr(TallowCompiler) c = NULL;
	g_autoptr(TallowModule) m = NULL;
	g_autoptr(GError) error = NULL;
	static const gchar src[] = "uses none;\n\nfn main() {\n\tprint(\"boxed\");\n}\n";

	c = new_compiler("lib-run-caps");
	m = tallow_compiler_load_source(c, "boxed.tlw", src, &error);
	g_assert_no_error(error);
	if (g_test_subprocess()) {
		gchar *text = NULL;

		tallow_module_run_main(m, NULL, &error);
		g_assert_no_error(error);
		g_assert_true(g_file_get_contents("/etc/passwd", &text, NULL, NULL));
		g_free(text);
		fflush(stdout);
		exit(0);
	}
	g_test_trap_subprocess(NULL, 60 * G_USEC_PER_SEC, G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_passed();
	g_test_trap_assert_stdout("boxed\n");
}

/*
 * A Tallow program drives libtallow through Tallow-1.0.gir: tallow renders
 * tests/libtallow/embed.tlw (GIR import, [str] arguments, a throwing gint
 * result), gcc links it against libtallow, and it checks and loads a
 * program of its own.
 */
static void
test_gir_embed(
	void
){
	g_autofree gchar *gir = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *src = NULL;
	g_autofree gchar *c_file = NULL;
	g_autofree gchar *exe = NULL;
	g_autofree gchar *std = NULL;
	g_autofree gchar *cache = NULL;
	g_autofree gchar *env_gir = NULL;
	g_autofree gchar *cmd = NULL;
	const gchar *tallow;
	const gchar *render[10];
	const gchar *sh[4];
	const gchar *run[4];
	TlwRun r;

	tallow = g_getenv("TLW_TALLOW");
	gir = g_build_filename(TLW_TEST_OUTDIR, "Tallow-1.0.gir", NULL);
	if (tallow == NULL || !g_file_test(gir, G_FILE_TEST_EXISTS)) {
		g_test_skip("needs TLW_TALLOW and Tallow-1.0.gir (make GIR=1 gir)");
		return;
	}
	dir = tlw_test_tmpdir("lib-gir-embed");
	remove_tree(dir);
	g_mkdir_with_parents(dir, 0755);
	src = g_build_filename(TLW_TEST_SRCDIR, "tests", "libtallow", "embed.tlw", NULL);
	c_file = g_build_filename(dir, "embed.c", NULL);
	exe = g_build_filename(dir, "embed", NULL);
	std = g_build_filename(TLW_TEST_SRCDIR, "std", NULL);
	cache = g_build_filename(dir, "cache", NULL);

	/* render with the GIR directory on TALLOW_GIR_PATH */
	env_gir = g_strdup_printf("TALLOW_GIR_PATH=%s", TLW_TEST_OUTDIR);
	render[0] = "env";
	render[1] = env_gir;
	render[2] = tallow;
	render[3] = "render";
	render[4] = "--std";
	render[5] = std;
	render[6] = src;
	render[7] = "-o";
	render[8] = c_file;
	render[9] = NULL;
	tlw_test_run(render, NULL, NULL, 60, &r);
	if (r.status != 0)
		g_error("render failed:\n%s", r.err);
	tlw_run_clear(&r);

	/* the generated C must build warning-free against libtallow */
	cmd = g_strdup_printf("gcc %s -I'%s/src/libtallow' -I'%s/src/runtime' '%s' -o '%s' -L'%s' -ltallow-1.0 -ltallow-rt-1.0 "
		"-Wl,-rpath,'%s' $(pkg-config --cflags --libs gio-2.0 gmodule-2.0)",
		g_getenv("TLW_GEN_CFLAGS") != NULL ? g_getenv("TLW_GEN_CFLAGS") : "-std=gnu89 -Werror",
		TLW_TEST_SRCDIR, TLW_TEST_SRCDIR, c_file, exe, TLW_TEST_OUTDIR, TLW_TEST_OUTDIR);
	sh[0] = "sh";
	sh[1] = "-c";
	sh[2] = cmd;
	sh[3] = NULL;
	tlw_test_run(sh, NULL, NULL, 120, &r);
	if (r.status != 0)
		g_error("gcc failed:\n%s", r.err);
	tlw_run_clear(&r);

	/* first run compiles the inner program, the second loads it from the cache */
	run[0] = exe;
	run[1] = std;
	run[2] = cache;
	run[3] = NULL;
	tlw_test_run(run, NULL, NULL, 120, &r);
	g_assert_cmpint(r.status, ==, 0);
	g_assert_cmpstr(r.out, ==, "rejected, names E0301: true\ncached: false\nfrom the loaded module\nstatus 0\n");
	tlw_run_clear(&r);
	tlw_test_run(run, NULL, NULL, 120, &r);
	g_assert_cmpint(r.status, ==, 0);
	g_assert_nonnull(strstr(r.out, "cached: true\n"));
	tlw_run_clear(&r);
}

int
main(
	int     argc,
	char  **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/libtallow/check", test_check);
	g_test_add_func("/libtallow/check-file", test_check_file);
	g_test_add_func("/libtallow/render", test_render);
	g_test_add_func("/libtallow/overflow-checks", test_overflow_checks);
	g_test_add_func("/libtallow/properties", test_properties);
	g_test_add_func("/libtallow/load-gcc", test_load_gcc);
	g_test_add_func("/libtallow/load-gccjit", test_load_gccjit);
	g_test_add_func("/libtallow/load-errors", test_load_errors);
	g_test_add_func("/libtallow/toolchain-error", test_toolchain_error);
	g_test_add_func("/libtallow/load-file", test_load_file);
	g_test_add_func("/libtallow/run-main-caps", test_run_main_caps);
	g_test_add_func("/libtallow/reload", test_reload);
	g_test_add_func("/libtallow/reload-refused", test_reload_refused);
	g_test_add_func("/libtallow/reload-watch", test_reload_watch);
	g_test_add_func("/libtallow/reload-migrate", test_reload_migrate);
	g_test_add_func("/libtallow/reload-migrate-refused", test_reload_migrate_refused);
	g_test_add_func("/libtallow/reload-migrate-fails", test_reload_migrate_fails);
	g_test_add_func("/libtallow/gir-embed", test_gir_embed);
	return g_test_run();
}
