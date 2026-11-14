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

/*
 * test_dap_cdeps:
 *
 * a program calling C builds under `tallow dap` with its C dependencies
 * (0.34): from the command line (--c-include, --cflags), from the launch
 * request ("include", "cflags", "libs"), and not without them
 */
static gchar *
dap_batch(
	const gchar    *dir,
	const gchar    *launch_args,
	const gchar    *opt1,
	const gchar    *opt2,
	const gchar    *opt3,
	const gchar    *opt4
){
	g_autoptr(GString) in = g_string_new(NULL);
	g_autofree gchar *launch = NULL;
	const gchar *bodies[3];
	const gchar *argv[8];
	gchar *out;
	guint i;
	TlwRun r;

	launch = g_strdup_printf("{\"seq\":2,\"type\":\"request\",\"command\":\"launch\",\"arguments\":%s}", launch_args);
	bodies[0] = "{\"seq\":1,\"type\":\"request\",\"command\":\"initialize\",\"arguments\":{}}";
	bodies[1] = launch;
	bodies[2] = "{\"seq\":3,\"type\":\"request\",\"command\":\"disconnect\",\"arguments\":{}}";
	for (i = 0; i < 3; i++)
		g_string_append_printf(in, "Content-Length: %u\r\n\r\n%s", (guint)strlen(bodies[i]), bodies[i]);
	argv[0] = tallow_path();
	argv[1] = "dap";
	argv[2] = opt1;
	argv[3] = opt2;
	argv[4] = opt3;
	argv[5] = opt4;
	argv[6] = NULL;
	tlw_test_run(argv, dir, in->str, 120, &r);
	out = g_strdup(r.out);
	tlw_run_clear(&r);
	return out;
}

static void
test_dap_cdeps(
	void
){
	g_autofree gchar *dir = tlw_test_tmpdir("debug-dap-cdeps");
	g_autofree gchar *csrc = g_build_filename(dir, "csrc", NULL);
	g_autofree gchar *h = g_build_filename(csrc, "twice.h", NULL);
	g_autofree gchar *cf = g_build_filename(csrc, "twice.c", NULL);
	g_autofree gchar *wrap = g_build_filename(dir, "wrap.tlw", NULL);
	g_autofree gchar *plain = NULL;
	g_autofree gchar *cli = NULL;
	g_autofree gchar *full = NULL;
	g_autofree gchar *none_out = NULL;
	g_autofree gchar *cli_out = NULL;
	g_autofree gchar *full_out = NULL;

	if (!have_gdb())
		return;
	g_assert_cmpint(g_mkdir_with_parents(csrc, 0755), ==, 0);
	g_assert_true(g_file_set_contents(h, "long c_twice(long n);\n", -1, NULL));
	g_assert_true(g_file_set_contents(cf, "long c_twice(long n) { return n * TWICE_FACTOR; }\n", -1, NULL));
	g_assert_true(g_file_set_contents(wrap,
		"extern include \"twice.h\";\nextern fn c_twice(n: i64) -> i64 = \"c_twice\";\n\n"
		"fn main() {\n\tprint(\"${c_twice(21)}\");\n}\n", -1, NULL));
	plain = g_strdup_printf("{\"program\":\"wrap.tlw\",\"cwd\":\"%s\"}", dir);
	cli = g_strdup_printf("{\"program\":\"wrap.tlw\",\"cwd\":\"%s\",\"libs\":\"csrc/twice.c\"}", dir);
	full = g_strdup_printf("{\"program\":\"wrap.tlw\",\"cwd\":\"%s\",\"include\":[\"csrc\"],"
		"\"cflags\":\"-DTWICE_FACTOR=2\",\"libs\":\"csrc/twice.c\"}", dir);

	/* without them the build fails, and the launch says so */
	none_out = dap_batch(dir, plain, NULL, NULL, NULL, NULL);
	g_assert_nonnull(strstr(none_out, "\"request_seq\":2,\"success\":false"));
	g_assert_nonnull(strstr(none_out, "tallow build -g wrap.tlw failed"));
	/* the command line's and the launch's together */
	cli_out = dap_batch(dir, cli, "--c-include", "csrc", "--cflags", "-DTWICE_FACTOR=2");
	if (strstr(cli_out, "\"request_seq\":2,\"success\":true") == NULL)
		g_test_message("%s", cli_out);
	g_assert_nonnull(strstr(cli_out, "\"request_seq\":2,\"success\":true"));
	/* the launch's alone */
	full_out = dap_batch(dir, full, NULL, NULL, NULL, NULL);
	if (strstr(full_out, "\"request_seq\":2,\"success\":true") == NULL)
		g_test_message("%s", full_out);
	g_assert_nonnull(strstr(full_out, "\"request_seq\":2,\"success\":true"));
}

/* ---- the suet debugger: time travel (0.32) ---- */

/* tallow-suet beside the tallow under test, else the test is skipped */
static gboolean
have_suet(
	void
){
	g_autofree gchar *dir = g_path_get_dirname(tallow_path());
	g_autofree gchar *suet = g_build_filename(dir, "tallow-suet", NULL);

	if (!g_file_test(suet, G_FILE_TEST_IS_EXECUTABLE)) {
		g_test_skip("tallow-suet was not built (libffi-devel)");
		return FALSE;
	}
	return TRUE;
}

/* start `tallow dap` and initialize it */
static void
dap_start(
	Dap    *d
){
	g_autoptr(GError) error = NULL;

	memset(d, 0, sizeof *d);
	d->proc = g_subprocess_new(G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE, &error, "timeout", DAP_TIMEOUT,
		tallow_path(), "dap", NULL);
	g_assert_no_error(error);
	d->in = g_subprocess_get_stdin_pipe(d->proc);
	d->out = g_subprocess_get_stdout_pipe(d->proc);
	d->buf = g_string_new(NULL);
	d->log = g_string_new(NULL);
	dap_send(d, "initialize", "{\"adapterID\":\"tallow\",\"linesStartAt1\":true}");
	g_free(dap_response(d, "initialize"));
}

/* disconnect and wait for the adapter to end */
static void
dap_stop(
	Dap    *d
){
	g_autoptr(GError) error = NULL;

	dap_send(d, "disconnect", NULL);
	g_free(dap_response(d, "disconnect"));
	g_assert_true(g_output_stream_close(d->in, NULL, NULL));
	g_assert_true(g_subprocess_wait_check(d->proc, NULL, &error));
	g_assert_no_error(error);
	g_string_free(d->buf, TRUE);
	g_string_free(d->log, TRUE);
	g_object_unref(d->proc);
}

/* send a request that resumes, take its response, wait for the stop */
static void
dap_go(
	Dap            *d,
	const gchar    *command,
	const gchar    *reason
){
	g_autofree gchar *want = g_strdup_printf("\"reason\":\"%s\"", reason);

	dap_send(d, command, "{\"threadId\":1}");
	g_free(dap_response(d, command));
	g_free(dap_wait(d, "\"event\":\"stopped\"", want));
}

/* the top frame is FUNCTION at LINE, and a local NAME has VALUE */
static void
dap_expect(
	Dap            *d,
	const gchar    *function,
	gint            line,
	const gchar    *name,
	const gchar    *value
){
	g_autofree gchar *frame = g_strdup_printf("\"id\":1,\"name\":\"%s\",\"line\":%d,", function, line);
	g_autofree gchar *var = NULL;
	gchar *m;

	dap_send(d, "stackTrace", "{\"threadId\":1}");
	m = dap_response(d, "stackTrace");
	if (strstr(m, frame) == NULL)
		g_test_message("want %s in %s", frame, m);
	g_assert_nonnull(strstr(m, frame));
	g_free(m);
	if (name == NULL)
		return;
	var = g_strdup_printf("{\"name\":\"%s\",\"value\":\"%s\"", name, value);
	dap_send(d, "variables", "{\"variablesReference\":1}");
	m = dap_response(d, "variables");
	if (strstr(m, var) == NULL)
		g_test_message("want %s in %s", var, m);
	g_assert_nonnull(strstr(m, var));
	g_free(m);
}

/* how often needle occurs in haystack */
static guint
count(
	const gchar    *haystack,
	const gchar    *needle
){
	guint n = 0;
	const gchar *at = haystack;

	while ((at = strstr(at, needle)) != NULL) {
		n++;
		at += strlen(needle);
	}
	return n;
}

/*
 * test_dap_suet:
 *
 * "backend": "suet": `tallow dap` hands the session to tallow-suet, which
 * runs the program on the VM with recording on. A breakpoint, locals and
 * a struct's fields, evaluate, stepIn / stepOut / next, continue with the
 * output; then time travel: stepBack to the loop's line, reverseContinue
 * to the previous hit of the breakpoint (the loop variable one less) and
 * to the start of the run; forward again without the output repeating;
 * the end of the run is a stop (reverseContinue from it lands on the last
 * hit), going on ends the session; the trace is written ("record").
 */
static void
test_dap_suet(
	void
){
	g_autofree gchar *src = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *trace = NULL;
	g_autofree gchar *args = NULL;
	g_autofree gchar *text = NULL;
	gchar *m = NULL;
	Dap d;

	if (!have_suet())
		return;
	src = debug_src("travel.tlw");
	dir = tlw_test_tmpdir("debug-dap-suet");
	trace = g_build_filename(dir, "travel.trace", NULL);
	dap_start(&d);

	args = g_strdup_printf("{\"program\":\"%s\",\"backend\":\"suet\",\"record\":\"%s\",\"snapshotInterval\":20}", src, trace);
	dap_send(&d, "launch", args);
	g_free(dap_response(&d, "launch"));
	g_free(dap_wait(&d, "\"event\":\"capabilities\"", "\"supportsStepBack\":true"));
	g_free(dap_wait(&d, "\"event\":\"initialized\"", NULL));

	g_free(args);
	args = g_strdup_printf("{\"source\":{\"path\":\"%s\"},\"breakpoints\":[{\"line\":20},{\"line\":1000}]}", src);
	dap_send(&d, "setBreakpoints", args);
	m = dap_response(&d, "setBreakpoints");
	g_assert_nonnull(strstr(m, "\"verified\":true,\"line\":20"));
	g_assert_nonnull(strstr(m, "\"verified\":false"));
	g_free(m);

	dap_send(&d, "configurationDone", NULL);
	g_free(dap_response(&d, "configurationDone"));
	g_free(dap_wait(&d, "\"event\":\"stopped\"", "\"reason\":\"breakpoint\""));
	dap_expect(&d, "main", 20, "i", "0");

	dap_send(&d, "variables", "{\"variablesReference\":1}");
	m = dap_response(&d, "variables");
	g_assert_nonnull(strstr(m, "{\"name\":\"total\",\"value\":\"0\",\"type\":\"i64\""));
	g_assert_nonnull(strstr(m, "{\"name\":\"names\",\"value\":\"2 items\",\"type\":\"own [str]\""));
	g_assert_nonnull(strstr(m, "{\"name\":\"origin\",\"value\":\"Point\",\"type\":\"own Point\",\"variablesReference\":1001}"));
	g_free(m);
	dap_send(&d, "variables", "{\"variablesReference\":1001}");
	m = dap_response(&d, "variables");
	g_assert_nonnull(strstr(m, "{\"name\":\"x\",\"value\":\"7\""));
	g_assert_nonnull(strstr(m, "{\"name\":\"label\",\"value\":\"\\\"origin\\\"\""));
	g_free(m);
	dap_send(&d, "evaluate", "{\"expression\":\"names[1]\",\"frameId\":1,\"context\":\"hover\"}");
	m = dap_response(&d, "evaluate");
	g_assert_nonnull(strstr(m, "\"result\":\"\\\"b\\\"\""));
	g_free(m);

	/* into square, out, over */
	dap_go(&d, "stepIn", "step");
	dap_expect(&d, "square", 11, "n", "0");
	dap_send(&d, "stackTrace", "{\"threadId\":1}");
	m = dap_response(&d, "stackTrace");
	g_assert_nonnull(strstr(m, "{\"id\":2,\"name\":\"main\",\"line\":20,"));
	g_assert_nonnull(strstr(m, "\"totalFrames\":2"));
	g_free(m);
	dap_go(&d, "stepOut", "step");
	dap_expect(&d, "main", 20, NULL, NULL);
	dap_go(&d, "next", "step");
	dap_expect(&d, "main", 21, "total", "0");

	/* forward over two rounds of the loop */
	dap_go(&d, "continue", "breakpoint");
	dap_expect(&d, "main", 20, "i", "1");
	dap_go(&d, "continue", "breakpoint");
	dap_expect(&d, "main", 20, "i", "2");
	g_assert_cmpuint(count(d.log->str, "step 1: 1"), ==, 1);

	/* backwards: the loop's line, the previous hit, the hit before, the start */
	dap_go(&d, "stepBack", "step");
	dap_expect(&d, "main", 19, NULL, NULL);
	dap_go(&d, "reverseContinue", "breakpoint");
	dap_expect(&d, "main", 20, "i", "1");
	dap_expect(&d, "main", 20, "total", "0");
	dap_go(&d, "reverseContinue", "breakpoint");
	dap_expect(&d, "main", 20, "i", "0");
	dap_go(&d, "reverseContinue", "entry");
	dap_expect(&d, "main", 16, NULL, NULL);

	/* forward again: the same hits, the output not repeated */
	dap_go(&d, "continue", "breakpoint");
	dap_expect(&d, "main", 20, "i", "0");
	dap_go(&d, "continue", "breakpoint");
	dap_go(&d, "continue", "breakpoint");
	dap_expect(&d, "main", 20, "i", "2");
	g_assert_cmpuint(count(d.log->str, "step 0: 0"), ==, 1);

	/* the end is a stop; from it, back to the last hit */
	dap_go(&d, "continue", "exited");
	g_assert_nonnull(strstr(d.log->str, "total 5 2 origin"));
	dap_go(&d, "reverseContinue", "breakpoint");
	dap_expect(&d, "main", 20, "i", "2");
	dap_go(&d, "continue", "exited");
	dap_send(&d, "continue", "{\"threadId\":1}");
	g_free(dap_response(&d, "continue"));
	g_free(dap_wait(&d, "\"event\":\"exited\"", "\"exitCode\":0"));
	g_free(dap_wait(&d, "\"event\":\"terminated\"", NULL));
	g_assert_cmpuint(count(d.log->str, "total 5 2 origin"), ==, 1);
	dap_stop(&d);

	g_assert_true(g_file_get_contents(trace, &text, NULL, NULL));
	g_assert_true(g_str_has_prefix(text, "{\"suet-trace\":1,"));
	g_assert_nonnull(strstr(text, "\"ext\":\"tlw_print\""));
	g_assert_nonnull(strstr(text, "{\"end\":\"exit\",\"code\":\"0\"}"));
}

/*
 * test_dap_suet_fault:
 *
 * A violated contract on suet is shown to the client (0.35.2). The
 * program's own: the runtime's message as stderr output, then a stopped
 * event with reason "exception" and the contract's text, where the frame
 * is the function. The adapter's own (a contract of suet's code breaking
 * inside tallow-suet dap, forced with TALLOW_SUET_DAP_FAULT=contract):
 * before 0.35.2 its message went into the program's stderr capture and
 * the client only saw the adapter end; now it gets the message as stderr
 * output, a stopped event (exception) with it, exited (134) and
 * terminated before the adapter aborts.
 */
static void
test_dap_suet_fault(
	void
){
	g_autofree gchar *src = NULL;
	g_autofree gchar *args = NULL;
	g_autoptr(GSubprocessLauncher) launcher = NULL;
	g_autoptr(GError) error = NULL;
	gchar *m = NULL;
	Dap d;

	if (!have_suet())
		return;
	src = debug_src("broken.tlw");
	args = g_strdup_printf("{\"program\":\"%s\",\"backend\":\"suet\"}", src);

	/* the program breaks its ensures */
	dap_start(&d);
	dap_send(&d, "launch", args);
	g_free(dap_response(&d, "launch"));
	g_free(dap_wait(&d, "\"event\":\"initialized\"", NULL));
	dap_send(&d, "configurationDone", NULL);
	g_free(dap_response(&d, "configurationDone"));
	m = dap_wait(&d, "\"event\":\"output\"", "\"category\":\"stderr\"");
	g_assert_nonnull(strstr(m, "tallow: contract violated: ensures result * 2 == n (broken.tlw:5)"));
	g_free(m);
	m = dap_wait(&d, "\"event\":\"stopped\"", "\"reason\":\"exception\"");
	g_assert_nonnull(strstr(m, "contract violated: ensures result * 2 == n (broken.tlw:5)"));
	g_free(m);
	dap_expect(&d, "half", 5, "n", "1");
	dap_stop(&d);

	/* the adapter breaks a contract of its own */
	memset(&d, 0, sizeof d);
	launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE);
	g_subprocess_launcher_setenv(launcher, "TALLOW_SUET_DAP_FAULT", "contract", TRUE);
	d.proc = g_subprocess_launcher_spawn(launcher, &error, "timeout", DAP_TIMEOUT, tallow_path(), "dap", NULL);
	g_assert_no_error(error);
	d.in = g_subprocess_get_stdin_pipe(d.proc);
	d.out = g_subprocess_get_stdout_pipe(d.proc);
	d.buf = g_string_new(NULL);
	d.log = g_string_new(NULL);
	dap_send(&d, "initialize", "{\"adapterID\":\"tallow\",\"linesStartAt1\":true}");
	g_free(dap_response(&d, "initialize"));
	dap_send(&d, "launch", args);
	g_free(dap_response(&d, "launch"));
	m = dap_wait(&d, "\"event\":\"output\"", "\"category\":\"stderr\"");
	g_assert_nonnull(strstr(m, "tallow: contract violated: requires n >= 0"));
	g_free(m);
	m = dap_wait(&d, "\"event\":\"stopped\"", "\"reason\":\"exception\"");
	g_assert_nonnull(strstr(m, "contract violated: requires n >= 0"));
	g_free(m);
	g_free(dap_wait(&d, "\"event\":\"exited\"", "\"exitCode\":134"));
	g_free(dap_wait(&d, "\"event\":\"terminated\"", NULL));
	(void)g_output_stream_close(d.in, NULL, NULL);
	g_assert_true(g_subprocess_wait(d.proc, NULL, NULL));
	g_assert_false(g_subprocess_get_successful(d.proc));
	g_string_free(d.buf, TRUE);
	g_string_free(d.log, TRUE);
	g_object_unref(d.proc);
}

/*
 * test_dap_suet_replay:
 *
 * Post-mortem: a run recorded with `tallow run --backend=suet --record`
 * is debugged from its trace alone ("replay", no "program"): the
 * breakpoints, the replayed output, reverseContinue.
 */
static void
test_dap_suet_replay(
	void
){
	g_autofree gchar *src = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *trace = NULL;
	g_autofree gchar *args = NULL;
	const gchar *argv[8];
	TlwRun r;
	gchar *m;
	Dap d;

	if (!have_suet())
		return;
	src = debug_src("travel.tlw");
	dir = tlw_test_tmpdir("debug-dap-suet-replay");
	trace = g_build_filename(dir, "travel.trace", NULL);
	argv[0] = tallow_path();
	argv[1] = "run";
	argv[2] = "--backend=suet";
	argv[3] = "--record";
	argv[4] = trace;
	argv[5] = src;
	argv[6] = NULL;
	tlw_test_run(argv, dir, NULL, 60, &r);
	g_assert_cmpint(r.status, ==, 0);
	g_assert_nonnull(strstr(r.out, "total 5 2 origin"));
	tlw_run_clear(&r);

	dap_start(&d);
	args = g_strdup_printf("{\"replay\":\"%s\"}", trace);
	dap_send(&d, "launch", args);
	g_free(dap_response(&d, "launch"));
	g_free(dap_wait(&d, "\"event\":\"initialized\"", NULL));
	g_free(args);
	args = g_strdup_printf("{\"source\":{\"path\":\"%s\"},\"breakpoints\":[{\"line\":21}]}", src);
	dap_send(&d, "setBreakpoints", args);
	g_free(dap_response(&d, "setBreakpoints"));
	dap_send(&d, "configurationDone", NULL);
	g_free(dap_response(&d, "configurationDone"));
	g_free(dap_wait(&d, "\"event\":\"stopped\"", "\"reason\":\"breakpoint\""));
	dap_expect(&d, "main", 21, "i", "0");
	dap_send(&d, "continue", "{\"threadId\":1}");
	g_free(dap_response(&d, "continue"));
	g_free(dap_wait(&d, "\"category\":\"stdout\"", "step 0: 0"));
	g_free(dap_wait(&d, "\"event\":\"stopped\"", "\"reason\":\"breakpoint\""));
	dap_expect(&d, "main", 21, "total", "1");
	dap_go(&d, "reverseContinue", "breakpoint");
	dap_expect(&d, "main", 21, "i", "0");
	dap_send(&d, "evaluate", "{\"expression\":\"total\",\"frameId\":1}");
	m = dap_response(&d, "evaluate");
	g_assert_nonnull(strstr(m, "\"result\":\"0\""));
	g_free(m);
	dap_stop(&d);
}

/*
 * every pipe the adapter reads other than its stdin (gdb's output) is
 * non-blocking: the serve loop reads gdb after handling the requests that
 * arrived with its output, which may have consumed it, and a blocking
 * read there hung the session at random (regression, 0.33)
 */
static void
assert_gdb_pipe_nonblocking(
	Dap    *d
){
	g_autofree gchar *children = NULL;
	g_autofree gchar *fddir = NULL;
	const gchar *name;
	GDir *dir;
	guint checked;
	glong pid;

	children = g_strdup_printf("/proc/%s/task/%s/children", g_subprocess_get_identifier(d->proc),
		g_subprocess_get_identifier(d->proc));
	{
		g_autofree gchar *text = NULL;

		if (!g_file_get_contents(children, &text, NULL, NULL)) {
			g_test_message("no %s: not checked", children);
			return;
		}
		pid = strtol(text, NULL, 10);
	}
	g_assert_cmpint(pid, >, 0);
	fddir = g_strdup_printf("/proc/%ld/fd", pid);
	dir = g_dir_open(fddir, 0, NULL);
	g_assert_nonnull(dir);
	checked = 0;
	while ((name = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *link = NULL;
		g_autofree gchar *path = NULL;
		g_autofree gchar *info = NULL;
		g_autofree gchar *infopath = NULL;
		gchar *flags;
		glong mode;

		if (strtol(name, NULL, 10) <= 2)
			continue;
		path = g_build_filename(fddir, name, NULL);
		link = g_file_read_link(path, NULL);
		if (link == NULL || !g_str_has_prefix(link, "pipe:"))
			continue;
		infopath = g_strdup_printf("/proc/%ld/fdinfo/%s", pid, name);
		g_assert_true(g_file_get_contents(infopath, &info, NULL, NULL));
		flags = strstr(info, "flags:");
		g_assert_nonnull(flags);
		mode = strtol(flags + 6, NULL, 8);
		/* O_RDONLY: a pipe read from */
		if ((mode & 03) != 0)
			continue;
		g_assert_cmphex((guint)(mode & 04000), ==, 04000);
		checked++;
	}
	g_dir_close(dir);
	g_assert_cmpuint(checked, >=, 1);
}

/*
 * test_dap_extras:
 *
 * The 0.33 requests of the gdb adapter: loadedSources (the program and
 * the modules it loaded), completions (locals under their Tallow names,
 * functions, and the fields after `p.`), setVariable on a local and on
 * a field shown under a variable (the program prints the new values),
 * and restart: a run killed at a breakpoint, rebuilt from an edited
 * source and run again under the same breakpoints.
 */
static void
test_dap_extras(
	void
){
	g_autofree gchar *orig = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *src = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *args = NULL;
	gchar *edited;
	gchar *m;
	Dap d;

	if (!have_gdb())
		return;
	/* a copy: the restart below edits it */
	orig = debug_src("values.tlw");
	dir = tlw_test_tmpdir("debug-dap-extras");
	src = g_build_filename(dir, "values.tlw", NULL);
	g_assert_true(g_file_get_contents(orig, &text, NULL, NULL));
	g_assert_true(g_file_set_contents(src, text, -1, NULL));

	dap_start(&d);
	m = strstr(d.log->str, "\"supportsRestartRequest\":true");
	g_assert_nonnull(m);
	g_assert_nonnull(strstr(d.log->str, "\"supportsSetVariable\":true"));
	g_assert_nonnull(strstr(d.log->str, "\"supportsCompletionsRequest\":true"));
	g_assert_nonnull(strstr(d.log->str, "\"supportsLoadedSourcesRequest\":true"));
	args = g_strdup_printf("{\"program\":\"%s\"}", src);
	dap_send(&d, "launch", args);
	g_free(dap_response(&d, "launch"));
	g_free(dap_wait(&d, "\"event\":\"initialized\"", NULL));
	assert_gdb_pipe_nonblocking(&d);
	g_free(args);
	args = g_strdup_printf("{\"source\":{\"path\":\"%s\"},\"breakpoints\":[{\"line\":46}]}", src);
	dap_send(&d, "setBreakpoints", args);
	g_free(dap_response(&d, "setBreakpoints"));
	dap_send(&d, "configurationDone", NULL);
	g_free(dap_response(&d, "configurationDone"));
	g_free(dap_wait(&d, "\"event\":\"stopped\"", "\"reason\":\"breakpoint\""));

	dap_send(&d, "loadedSources", NULL);
	m = dap_response(&d, "loadedSources");
	g_assert_nonnull(strstr(m, "{\"name\":\"values.tlw\",\"path\":\""));
	g_assert_nonnull(strstr(m, "\"name\":\"prelude.tlw\""));
	g_free(m);

	/* locals by their Tallow names, then functions */
	dap_send(&d, "completions", "{\"text\":\"na\",\"column\":3,\"frameId\":1001}");
	m = dap_response(&d, "completions");
	g_assert_nonnull(strstr(m, "{\"label\":\"named\",\"type\":\"variable\",\"start\":0,\"length\":2}"));
	g_assert_nonnull(strstr(m, "{\"label\":\"names\",\"type\":\"variable\""));
	g_assert_null(strstr(m, "\"label\":\"none_opt\""));
	g_free(m);
	dap_send(&d, "completions", "{\"text\":\"ta\",\"column\":3,\"frameId\":1001}");
	m = dap_response(&d, "completions");
	g_assert_nonnull(strstr(m, "{\"label\":\"take\",\"type\":\"function\""));
	g_free(m);
	dap_send(&d, "completions", "{\"text\":\"1 + p.l\",\"column\":8,\"frameId\":1001}");
	m = dap_response(&d, "completions");
	g_assert_nonnull(strstr(m, "{\"label\":\"label\",\"type\":\"field\",\"start\":6,\"length\":1}"));
	g_assert_null(strstr(m, "\"label\":\"x\""));
	g_free(m);

	/* a local: x was 2, flag true */
	dap_send(&d, "setVariable", "{\"variablesReference\":1001,\"name\":\"x\",\"value\":\"41\"}");
	m = dap_response(&d, "setVariable");
	g_assert_nonnull(strstr(m, "\"value\":\"41\""));
	g_free(m);
	dap_send(&d, "setVariable", "{\"variablesReference\":1001,\"name\":\"flag\",\"value\":\"false\"}");
	m = dap_response(&d, "setVariable");
	g_assert_nonnull(strstr(m, "\"value\":\"false\",\"type\":\"bool\""));
	g_free(m);
	/* a field under a variable: p.y (take(p) sums x and y) */
	dap_send(&d, "variables", "{\"variablesReference\":1001}");
	m = dap_response(&d, "variables");
	g_assert_nonnull(strstr(m, "{\"name\":\"p\",\"value\":\"Point\""));
	edited = strstr(m, "{\"name\":\"p\",");
	edited = strstr(edited, "\"variablesReference\":");
	g_assert_nonnull(edited);
	g_free(args);
	args = g_strdup_printf("{\"variablesReference\":%ld,\"name\":\"y\",\"value\":\"20\"}",
		strtol(edited + strlen("\"variablesReference\":"), NULL, 10));
	g_free(m);
	dap_send(&d, "setVariable", args);
	m = dap_response(&d, "setVariable");
	g_assert_nonnull(strstr(m, "\"value\":\"20\""));
	g_free(m);
	dap_send(&d, "setVariable", "{\"variablesReference\":1001,\"name\":\"nope\",\"value\":\"1\"}");
	m = dap_wait(&d, "\"command\":\"setVariable\"", "\"success\":false");
	g_assert_nonnull(strstr(m, "no local `nope`"));
	g_free(m);
	dap_send(&d, "continue", "{\"threadId\":1}");
	g_free(dap_response(&d, "continue"));
	/* x 41, flag false, sum 1 + 20 */
	g_free(dap_wait(&d, "\"category\":\"stdout\"", "9 6 7 4 0 2 3 false 41 21"));
	g_free(dap_wait(&d, "\"event\":\"exited\"", "\"exitCode\":0"));

	/* restart after the end, from an edited source: the breakpoint holds */
	edited = g_strdup_printf("%s", text);
	g_assert_nonnull(strstr(edited, "let k = 5;"));
	memcpy(strstr(edited, "let k = 5;"), "let k = 8;", 10);
	g_assert_true(g_file_set_contents(src, edited, -1, NULL));
	g_free(edited);
	dap_send(&d, "restart", NULL);
	g_free(dap_response(&d, "restart"));
	g_free(dap_wait(&d, "\"event\":\"stopped\"", "\"reason\":\"breakpoint\""));
	dap_send(&d, "stackTrace", "{\"threadId\":1}");
	m = dap_response(&d, "stackTrace");
	g_assert_nonnull(strstr(m, "\"id\":1001,\"name\":\"main\",\"line\":46"));
	g_free(m);
	dap_send(&d, "evaluate", "{\"expression\":\"k\",\"frameId\":1001}");
	m = dap_response(&d, "evaluate");
	g_assert_nonnull(strstr(m, "\"result\":\"8\""));
	g_free(m);
	/* restart while stopped: no exited or terminated for the killed run */
	g_string_truncate(d.log, 0);
	dap_send(&d, "restart", "{\"arguments\":{\"program\":\"values.tlw\",\"args\":[\"a\"]}}");
	g_free(dap_response(&d, "restart"));
	g_free(dap_wait(&d, "\"event\":\"stopped\"", "\"reason\":\"breakpoint\""));
	g_assert_null(strstr(d.log->str, "\"event\":\"exited\""));
	g_assert_null(strstr(d.log->str, "\"event\":\"terminated\""));
	dap_send(&d, "continue", "{\"threadId\":1}");
	g_free(dap_response(&d, "continue"));
	g_free(dap_wait(&d, "\"category\":\"stdout\"", "9 9 7 4 0 2 3 true 2 3"));
	g_free(dap_wait(&d, "\"event\":\"terminated\"", NULL));
	dap_stop(&d);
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
	g_test_add_func("/debug/dap-cdeps", test_dap_cdeps);
	g_test_add_func("/debug/dap-extras", test_dap_extras);
	g_test_add_func("/debug/dap-suet", test_dap_suet);
	g_test_add_func("/debug/dap-suet-replay", test_dap_suet_replay);
	g_test_add_func("/debug/dap-suet-fault", test_dap_suet_fault);
	return g_test_run();
}
