/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * test-debug.c - debugging Tallow programs (tallow 0.19): `-g` line
 * directives, the gdb pretty-printers (sourced, and auto-loaded from the
 * runtime's .debug_gdb_scripts section) and a scripted `tallow dap`
 * session over gdb. Every case is skipped when gdb is not installed
 * (Fedora package: gdb). The programs are under tests/debug/.
 */

#include <string.h>
#include <gio/gio.h>
#include "tlw-test.h"

#define DAP_TIMEOUT "120"

/* the compiler under test */
static const gchar *
tallow_path(
	void
){
	const gchar *t = g_getenv("TLW_TALLOW");

	return t != NULL ? t : "build/release/tallow";
}

/* tests/debug/NAME */
static gchar *
debug_src(
	const gchar    *name
){
	return g_build_filename(TLW_TEST_SRCDIR, "tests", "debug", name, NULL);
}

/* gdb on PATH, else the test is skipped */
static gboolean
have_gdb(
	void
){
	g_autofree gchar *gdb = g_find_program_in_path("gdb");

	if (gdb == NULL) {
		g_test_skip("gdb is not installed (Fedora package: gdb)");
		return FALSE;
	}
	return TRUE;
}

/* tallow build -g SRC -o DIR/EXE */
static gchar *
build_debug(
	const gchar    *dir,
	const gchar    *name
){
	g_autofree gchar *src = debug_src(name);
	g_autofree gchar *base = g_strndup(name, strlen(name) - 4);
	gchar *exe = g_build_filename(dir, base, NULL);
	const gchar *argv[7];
	TlwRun r;

	argv[0] = tallow_path();
	argv[1] = "build";
	argv[2] = "-g";
	argv[3] = src;
	argv[4] = "-o";
	argv[5] = exe;
	argv[6] = NULL;
	tlw_test_run(argv, dir, NULL, 120, &r);
	if (r.status != 0)
		g_test_message("build -g %s:\n%s%s", name, r.out, r.err);
	g_assert_cmpint(r.status, ==, 0);
	tlw_run_clear(&r);
	return exe;
}

/* the `$N = ...` lines of a gdb batch run */
static gchar *
value_lines(
	const gchar    *out
){
	g_auto(GStrv) lines = g_strsplit(out, "\n", -1);
	GString *keep = g_string_new(NULL);
	guint i;

	for (i = 0; lines[i] != NULL; i++) {
		if (lines[i][0] == '$')
			g_string_append_printf(keep, "%s\n", lines[i]);
	}
	return g_string_free(keep, FALSE);
}

/*
 * test_lines:
 *
 * `render -g` places every statement at its .tlw line (and leaves the
 * function back in the C afterwards); `--no-line` wins over `-g`.
 */
static void
test_lines(
	void
){
	g_autofree gchar *src = debug_src("values.tlw");
	g_autofree gchar *want = NULL;
	const gchar *at;
	const gchar *argv[6];
	TlwRun r;

	argv[0] = tallow_path();
	argv[1] = "render";
	argv[2] = "-g";
	argv[3] = src;
	argv[4] = NULL;
	tlw_test_run(argv, NULL, NULL, 60, &r);
	g_assert_cmpint(r.status, ==, 0);
	want = g_strdup_printf("#line 47 \"%s\"\n", src);
	/* the line before the call is its #line */
	at = strstr(r.out, "tlw_print((");
	g_assert_nonnull(at);
	while (at > r.out && at[-1] == '\t')
		at--;
	g_assert_true(at - r.out > (glong)strlen(want));
	g_assert_true(strncmp(at - strlen(want), want, strlen(want)) == 0);
	g_assert_nonnull(strstr(r.out, "#line 25 \""));
	g_assert_nonnull(strstr(r.out, "\"<stdout>\""));
	tlw_run_clear(&r);
	argv[3] = "--no-line";
	argv[4] = src;
	argv[5] = NULL;
	tlw_test_run(argv, NULL, NULL, 60, &r);
	g_assert_cmpint(r.status, ==, 0);
	g_assert_null(strstr(r.out, "#line"));
	tlw_run_clear(&r);
}

/*
 * test_printers:
 *
 * Sums, tuples, options, closures and shadowed locals through the
 * printers, at a breakpoint on a .tlw line (golden tests/debug/printers.out).
 */
static void
test_printers(
	void
){
	g_autofree gchar *dir = NULL;
	g_autofree gchar *exe = NULL;
	g_autofree gchar *py = NULL;
	g_autofree gchar *script = NULL;
	g_autofree gchar *golden = NULL;
	g_autofree gchar *got = NULL;
	const gchar *argv[9];
	TlwRun r;

	if (!have_gdb())
		return;
	dir = tlw_test_tmpdir("debug-printers");
	exe = build_debug(dir, "values.tlw");
	py = g_build_filename(TLW_TEST_SRCDIR, "src", "gdb", "tallow_gdb.py", NULL);
	script = debug_src("printers.gdb");
	golden = debug_src("printers.out");
	argv[0] = "gdb";
	argv[1] = "-batch";
	argv[2] = "-nx";
	argv[3] = "-iex";
	argv[4] = g_strdup_printf("source %s", py);
	argv[5] = "-x";
	argv[6] = script;
	argv[7] = exe;
	argv[8] = NULL;
	tlw_test_run(argv, dir, NULL, 120, &r);
	g_free((gchar *)argv[4]);
	got = value_lines(r.out);
	if (strlen(got) == 0)
		g_test_message("gdb:\n%s%s", r.out, r.err);
	tlw_test_golden(golden, got);
	tlw_run_clear(&r);
}

/*
 * test_numbers:
 *
 * BigInt, Rational and BigFloat read from GMP / MPFR memory (skipped in a
 * runtime built without them).
 */
static void
test_numbers(
	void
){
	g_autofree gchar *dir = NULL;
	g_autofree gchar *exe = NULL;
	g_autofree gchar *py = NULL;
	g_autofree gchar *got = NULL;
	const gchar *argv[24];
	guint i = 0;
	TlwRun r;

	if (g_strcmp0(g_getenv("TLW_HAVE_GMP"), "1") != 0) {
		g_test_skip("tallow.num needs GMP and MPFR");
		return;
	}
	if (!have_gdb())
		return;
	dir = tlw_test_tmpdir("debug-numbers");
	exe = build_debug(dir, "numbers.tlw");
	py = g_strdup_printf("source %s/src/gdb/tallow_gdb.py", TLW_TEST_SRCDIR);
	argv[i++] = "gdb";
	argv[i++] = "-batch";
	argv[i++] = "-nx";
	argv[i++] = "-iex";
	argv[i++] = py;
	argv[i++] = "-ex";
	argv[i++] = "set debuginfod enabled off";
	argv[i++] = "-ex";
	argv[i++] = "break numbers.tlw:10";
	argv[i++] = "-ex";
	argv[i++] = "run";
	argv[i++] = "-ex";
	argv[i++] = "print big";
	argv[i++] = "-ex";
	argv[i++] = "print neg";
	argv[i++] = "-ex";
	argv[i++] = "print third";
	argv[i++] = "-ex";
	argv[i++] = "print pi";
	argv[i++] = exe;
	argv[i] = NULL;
	tlw_test_run(argv, dir, NULL, 120, &r);
	got = value_lines(r.out);
	g_assert_cmpstr(got, ==, "$1 = 15511210043330985984000000\n$2 = -51090942171709440000\n$3 = 1/3\n$4 = 3.141592653589793238462643383279\n");
	tlw_run_clear(&r);
}

/*
 * test_autoload:
 *
 * A program carries the printers in .debug_gdb_scripts: on the safe path
 * gdb loads them without being told where they are.
 */
static void
test_autoload(
	void
){
	g_autofree gchar *dir = NULL;
	g_autofree gchar *exe = NULL;
	g_autofree gchar *safe = NULL;
	const gchar *argv[10];
	TlwRun r;

	if (!have_gdb())
		return;
	dir = tlw_test_tmpdir("debug-autoload");
	exe = build_debug(dir, "values.tlw");
	safe = g_strdup_printf("add-auto-load-safe-path %s", dir);
	argv[0] = "gdb";
	argv[1] = "-batch";
	argv[2] = "-nx";
	argv[3] = "-iex";
	argv[4] = safe;
	argv[5] = "-ex";
	argv[6] = "info pretty-printer";
	argv[7] = exe;
	argv[8] = NULL;
	tlw_test_run(argv, dir, NULL, 120, &r);
	if (strstr(r.out, "  tallow") == NULL)
		g_test_message("gdb:\n%s%s", r.out, r.err);
	g_assert_nonnull(strstr(r.out, "  tallow"));
	tlw_run_clear(&r);
}

/* ---- a scripted DAP session ---- */

typedef struct
{
	GSubprocess    *proc;
	GOutputStream  *in;
	GInputStream   *out;
	GString        *buf;
	/* every message received, in order, for failure messages */
	GString        *log;
	gint            seq;
} Dap;

static void
dap_send(
	Dap            *d,
	const gchar    *command,
	const gchar    *arguments
){
	g_autofree gchar *body = NULL;
	g_autofree gchar *msg = NULL;

	d->seq++;
	body = g_strdup_printf("{\"seq\":%d,\"type\":\"request\",\"command\":\"%s\",\"arguments\":%s}", d->seq, command,
		arguments != NULL ? arguments : "{}");
	msg = g_strdup_printf("Content-Length: %u\r\n\r\n%s", (guint)strlen(body), body);
	g_assert_true(g_output_stream_write_all(d->in, msg, strlen(msg), NULL, NULL, NULL));
	g_assert_true(g_output_stream_flush(d->in, NULL, NULL));
}

/* the next framed message from the adapter, or NULL at the end */
static gchar *
dap_next(
	Dap    *d
){
	for (;;) {
		gchar *end = strstr(d->buf->str, "\r\n\r\n");
		gchar chunk[4096];
		gssize n;

		if (end != NULL) {
			gchar *cl = strstr(d->buf->str, "Content-Length:");
			gsize head = (gsize)(end - d->buf->str) + 4;
			glong len;

			g_assert_nonnull(cl);
			len = strtol(cl + 15, NULL, 10);
			if (d->buf->len >= head + (gsize)len) {
				gchar *body = g_strndup(d->buf->str + head, (gsize)len);

				g_string_erase(d->buf, 0, (gssize)(head + (gsize)len));
				g_string_append_printf(d->log, "%s\n", body);
				return body;
			}
		}
		n = g_input_stream_read(d->out, chunk, sizeof chunk, NULL, NULL);
		if (n <= 0)
			return NULL;
		g_string_append_len(d->buf, chunk, n);
	}
}

/* read until a message containing every needle; it is returned */
static gchar *
dap_wait(
	Dap            *d,
	const gchar    *needle,
	const gchar    *needle2
){
	for (;;) {
		gchar *m = dap_next(d);

		if (m == NULL) {
			g_test_message("tallow dap ended waiting for %s; it sent:\n%s", needle, d->log->str);
			g_assert_not_reached();
		}
		if (strstr(m, needle) != NULL && (needle2 == NULL || strstr(m, needle2) != NULL))
			return m;
		g_free(m);
	}
}

/* the response to the last request */
static gchar *
dap_response(
	Dap            *d,
	const gchar    *command
){
	g_autofree gchar *rs = g_strdup_printf("\"request_seq\":%d,", d->seq);
	g_autofree gchar *cmd = g_strdup_printf("\"command\":\"%s\"", command);
	gchar *m = dap_wait(d, rs, cmd);

	if (strstr(m, "\"success\":true") == NULL)
		g_test_message("%s failed: %s", command, m);
	g_assert_nonnull(strstr(m, "\"success\":true"));
	return m;
}

/*
 * test_dap:
 *
 * initialize, launch (build -g + gdb), a breakpoint on a .tlw line, the
 * stop there, frames in the .tlw file under Tallow names, locals under
 * Tallow names and types (temporaries hidden, a shadowed `x`), the
 * children of a sum, evaluate, stepIn into a function whose own parameter
 * shows once, stepOut, next, continue to the program's output and exit,
 * and disconnect.
 */
static void
test_dap(
	void
){
	g_autofree gchar *src = NULL;
	g_autofree gchar *args = NULL;
	gchar *m = NULL;
	g_autoptr(GError) error = NULL;
	Dap d;

	if (!have_gdb())
		return;
	src = debug_src("values.tlw");
	memset(&d, 0, sizeof d);
	/* `timeout` ends a stuck adapter, so the reads below cannot hang the suite */
	d.proc = g_subprocess_new(G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE, &error, "timeout", DAP_TIMEOUT,
		tallow_path(), "dap", NULL);
	g_assert_no_error(error);
	d.in = g_subprocess_get_stdin_pipe(d.proc);
	d.out = g_subprocess_get_stdout_pipe(d.proc);
	d.buf = g_string_new(NULL);
	d.log = g_string_new(NULL);

	dap_send(&d, "initialize", "{\"adapterID\":\"tallow\",\"linesStartAt1\":true}");
	g_free(dap_response(&d, "initialize"));

	args = g_strdup_printf("{\"program\":\"%s\"}", src);
	dap_send(&d, "launch", args);
	g_free(dap_response(&d, "launch"));
	g_free(dap_wait(&d, "\"event\":\"initialized\"", NULL));

	g_free(args);
	args = g_strdup_printf("{\"source\":{\"path\":\"%s\"},\"breakpoints\":[{\"line\":46},{\"line\":1000}]}", src);
	dap_send(&d, "setBreakpoints", args);
	m = dap_response(&d, "setBreakpoints");
	g_assert_nonnull(strstr(m, "\"verified\":true,\"line\":46"));
	g_assert_nonnull(strstr(m, "\"verified\":false"));
	g_free(m);

	dap_send(&d, "configurationDone", NULL);
	g_free(dap_response(&d, "configurationDone"));
	g_free(dap_wait(&d, "\"event\":\"stopped\"", "\"reason\":\"breakpoint\""));

	dap_send(&d, "threads", NULL);
	m = dap_response(&d, "threads");
	g_assert_nonnull(strstr(m, "\"id\":1"));
	g_free(m);

	dap_send(&d, "stackTrace", "{\"threadId\":1}");
	m = dap_response(&d, "stackTrace");
	g_assert_nonnull(strstr(m, "\"id\":1001,\"name\":\"main\",\"line\":46"));
	g_assert_nonnull(strstr(m, "\"name\":\"values.tlw\""));
	g_assert_nonnull(strstr(m, "\"totalFrames\":1"));
	g_free(m);

	dap_send(&d, "scopes", "{\"frameId\":1001}");
	m = dap_response(&d, "scopes");
	g_assert_nonnull(strstr(m, "\"variablesReference\":1001"));
	g_free(m);

	dap_send(&d, "variables", "{\"variablesReference\":1001}");
	m = dap_response(&d, "variables");
	g_assert_nonnull(strstr(m, "{\"name\":\"shape\",\"value\":\"Rect\",\"type\":\"own Shape\",\"variablesReference\":1000000"));
	g_assert_nonnull(strstr(m, "{\"name\":\"empty\",\"value\":\"Empty\""));
	g_assert_nonnull(strstr(m, "{\"name\":\"pair\",\"value\":\"(7, \\\"seven\\\")\""));
	g_assert_nonnull(strstr(m, "{\"name\":\"add\",\"value\":\"<lambda at values.tlw:36>\""));
	g_assert_nonnull(strstr(m, "{\"name\":\"opt\",\"value\":\"some(4)\",\"type\":\"?i64\""));
	g_assert_nonnull(strstr(m, "{\"name\":\"none_opt\",\"value\":\"none\""));
	g_assert_nonnull(strstr(m, "{\"name\":\"names\",\"value\":\"2 items\",\"type\":\"own [str]\""));
	g_assert_nonnull(strstr(m, "{\"name\":\"flag\",\"value\":\"true\",\"type\":\"bool\""));
	g_assert_nonnull(strstr(m, "{\"name\":\"x (shadowed)\",\"value\":\"1\""));
	g_assert_nonnull(strstr(m, "{\"name\":\"x\",\"value\":\"2\""));
	g_assert_null(strstr(m, "\"name\":\"tlw_"));
	g_assert_null(strstr(m, "\"name\":\"x_2\""));
	g_free(m);

	/* the children of a sum: the active variant's fields */
	dap_send(&d, "variables", "{\"variablesReference\":1000000}");
	m = dap_response(&d, "variables");
	g_assert_nonnull(strstr(m, "{\"name\":\"w\",\"value\":\"2\",\"type\":\"f64\""));
	g_assert_nonnull(strstr(m, "{\"name\":\"h\",\"value\":\"3\""));
	g_free(m);

	dap_send(&d, "evaluate", "{\"expression\":\"p.label\",\"frameId\":1001,\"context\":\"hover\"}");
	m = dap_response(&d, "evaluate");
	g_assert_nonnull(strstr(m, "\"result\":\"\\\"origin\\\"\",\"type\":\"str\""));
	g_free(m);

	dap_send(&d, "evaluate", "{\"expression\":\"k * 2\",\"frameId\":1001,\"context\":\"repl\"}");
	m = dap_response(&d, "evaluate");
	g_assert_nonnull(strstr(m, "\"result\":\"10\""));
	g_free(m);

	dap_send(&d, "stepIn", "{\"threadId\":1}");
	g_free(dap_response(&d, "stepIn"));
	g_free(dap_wait(&d, "\"event\":\"stopped\"", "\"reason\":\"step\""));
	dap_send(&d, "stackTrace", "{\"threadId\":1}");
	m = dap_response(&d, "stackTrace");
	g_assert_nonnull(strstr(m, "\"id\":1001,\"name\":\"take\",\"line\":25"));
	g_assert_nonnull(strstr(m, "\"id\":1002,\"name\":\"main\",\"line\":46"));
	g_free(m);

	/* an own parameter shows once, under its Tallow name */
	dap_send(&d, "variables", "{\"variablesReference\":1001}");
	m = dap_response(&d, "variables");
	g_assert_nonnull(strstr(m, "{\"name\":\"p\",\"value\":\"Point\",\"type\":\"own Point\""));
	g_assert_null(strstr(m, "p_owned"));
	g_assert_null(strstr(strstr(m, "\"name\":\"p\"") + 1, "\"name\":\"p\""));
	g_free(m);

	dap_send(&d, "stepOut", "{\"threadId\":1}");
	g_free(dap_response(&d, "stepOut"));
	g_free(dap_wait(&d, "\"event\":\"stopped\"", "\"reason\":\"step\""));

	/* next: line 47 */
	dap_send(&d, "next", "{\"threadId\":1}");
	g_free(dap_response(&d, "next"));
	g_free(dap_wait(&d, "\"event\":\"stopped\"", "\"reason\":\"step\""));
	dap_send(&d, "stackTrace", "{\"threadId\":1}");
	m = dap_response(&d, "stackTrace");
	g_assert_nonnull(strstr(m, "\"name\":\"main\",\"line\":47"));
	g_free(m);

	dap_send(&d, "continue", "{\"threadId\":1}");
	g_free(dap_response(&d, "continue"));
	g_free(dap_wait(&d, "\"category\":\"stdout\"", "9 6 7 4 0 2 3 true 2 3"));
	g_free(dap_wait(&d, "\"event\":\"exited\"", "\"exitCode\":0"));
	g_free(dap_wait(&d, "\"event\":\"terminated\"", NULL));

	dap_send(&d, "disconnect", NULL);
	g_free(dap_response(&d, "disconnect"));
	g_assert_true(g_output_stream_close(d.in, NULL, NULL));
	g_assert_true(g_subprocess_wait_check(d.proc, NULL, &error));
	g_assert_no_error(error);

	g_string_free(d.buf, TRUE);
	g_string_free(d.log, TRUE);
	g_object_unref(d.proc);
}

/*
 * test_dap_errors:
 *
 * A launch without a program and one of a program that does not compile
 * fail with a message; an unknown request is refused.
 */
static void
test_dap_errors(
	void
){
	g_autofree gchar *dir = tlw_test_tmpdir("debug-dap-errors");
	g_autofree gchar *bad = g_build_filename(dir, "bad.tlw", NULL);
	g_autoptr(GString) in = g_string_new(NULL);
	g_autofree gchar *launch = NULL;
	const gchar *argv[3];
	const gchar *bodies[4];
	guint i;
	TlwRun r;

	g_assert_true(g_file_set_contents(bad, "fn main() {\n\tlet x = nope;\n}\n", -1, NULL));
	launch = g_strdup_printf("{\"seq\":3,\"type\":\"request\",\"command\":\"launch\",\"arguments\":{\"program\":\"%s\"}}", bad);
	bodies[0] = "{\"seq\":1,\"type\":\"request\",\"command\":\"initialize\",\"arguments\":{}}";
	bodies[1] = "{\"seq\":2,\"type\":\"request\",\"command\":\"launch\",\"arguments\":{}}";
	bodies[2] = launch;
	bodies[3] = "{\"seq\":4,\"type\":\"request\",\"command\":\"attach\",\"arguments\":{}}";
	for (i = 0; i < 4; i++)
		g_string_append_printf(in, "Content-Length: %u\r\n\r\n%s", (guint)strlen(bodies[i]), bodies[i]);
	argv[0] = tallow_path();
	argv[1] = "dap";
	argv[2] = NULL;
	tlw_test_run(argv, dir, in->str, 60, &r);
	g_assert_cmpint(r.status, ==, 0);
	g_assert_nonnull(strstr(r.out, "\"request_seq\":1,\"success\":true"));
	g_assert_nonnull(strstr(r.out, "\"request_seq\":2,\"success\":false"));
	g_assert_nonnull(strstr(r.out, "launch needs \\\"program\\\""));
	g_assert_nonnull(strstr(r.out, "\"request_seq\":3,\"success\":false"));
	g_assert_nonnull(strstr(r.out, "E0301"));
	g_assert_nonnull(strstr(r.out, "unsupported request: attach"));
	tlw_run_clear(&r);
}

int
main(
	int     argc,
	char  **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/debug/lines", test_lines);
	g_test_add_func("/debug/printers", test_printers);
	g_test_add_func("/debug/numbers", test_numbers);
	g_test_add_func("/debug/autoload", test_autoload);
	g_test_add_func("/debug/dap", test_dap);
	g_test_add_func("/debug/dap-errors", test_dap_errors);
	return g_test_run();
}
