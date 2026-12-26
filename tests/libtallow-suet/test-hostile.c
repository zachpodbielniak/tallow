/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * test-hostile.c - programs that try to harm the process that runs them.
 * Every program here is loaded the way a plugin host loads an untrusted
 * plugin (the sandbox on, no capability, no GIR, a memory limit); it must
 * end with an error of the library, never with the end of the process.
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 */

#include "tallow-suet.h"
#include "tlw-test.h"

#include <string.h>

/* the memory limit of every program here */
#define MAX_MEMORY (16 * 1024 * 1024)

/* a host function that takes anything */
static gboolean
h_sink(
	TallowSuet      *self,
	const GValue    *args,
	guint            n_args,
	GValue          *result,
	gpointer         user_data,
	GError         **error
){
	(void)self;
	(void)args;
	(void)n_args;
	(void)error;
	(*(gint *)user_data)++;
	g_value_init(result, G_TYPE_INT64);
	g_value_set_int64(result, 1);
	return TRUE;
}

/* how often h_sink ran */
static gint sunk;

/* a host as an application configures it for a plugin without grants */
static TallowSuet *
plugin_host(
	void
){
	TallowSuet *vm;

	vm = tallow_suet_new();
	tallow_suet_set_std_dir(vm, TLW_TEST_SRCDIR "/std");
	tallow_suet_set_sandbox(vm, TRUE);
	tallow_suet_set_restrict_gir(vm, TRUE);
	tallow_suet_set_max_steps(vm, 10000000);
	tallow_suet_set_max_memory(vm, MAX_MEMORY);
	tallow_suet_add_host_function(vm, "h_sink", h_sink, &sunk, NULL);
	return vm;
}

/*
 * run `fn f() -> i64` of @source: it must fail with @code and a message
 * that holds @text (or, @code -1, return @want)
 */
static void
check_program(
	const gchar    *source,
	gint            code,
	const gchar    *text,
	gint64          want
){
	g_autoptr(TallowSuet) vm = plugin_host();
	g_autoptr(GError) error = NULL;
	GValue r = G_VALUE_INIT;
	gboolean ok;

	if (!tallow_suet_load_source(vm, "p.tlw", source, &error))
		g_error("load: %s\n%s", error->message, source);
	ok = tallow_suet_call(vm, "f", NULL, 0, &r, &error);
	if (code < 0) {
		g_assert_no_error(error);
		g_assert_true(ok);
		g_assert_cmpint(g_value_get_int64(&r), ==, want);
		g_value_unset(&r);
		return;
	}
	g_assert_false(ok);
	g_assert_error(error, TALLOW_SUET_ERROR, code);
	if (strstr(error->message, text) == NULL)
		g_error("`%s` expected in `%s`", text, error->message);
}

static void
check_fails(
	const gchar    *source,
	gint            code,
	const gchar    *text
){
	check_program(source, code, text, 0);
}

static void
check_returns(
	const gchar    *source,
	gint64          want
){
	check_program(source, -1, NULL, want);
}

/* a panic inside a runtime function is the program's, not the process's */
static void
test_runtime_panics(
	void
){
	check_fails("import tallow.math;\nfn f() -> i64 {\n\tlet n = \"\".len();\n\treturn div_floor(1, n);\n}\n",
		TALLOW_SUET_ERROR_PANIC, "division by zero");
	check_fails("import tallow.math;\nfn f() -> i64 {\n\tlet n = \"\".len();\n\treturn mod_floor(1, n);\n}\n",
		TALLOW_SUET_ERROR_PANIC, "division by zero");
	check_fails("import tallow.math;\nfn f() -> i64 {\n\tlet n = \"\".len();\n\treturn isqrt(n - 1);\n}\n",
		TALLOW_SUET_ERROR_PANIC, "square root of a negative integer");
	check_fails("fn f() -> i64 {\n\treturn uuid_version(uuid_v7_from(-1, [1, 2]));\n}\n",
		TALLOW_SUET_ERROR_PANIC, "uuid_v7_from: unix_ts_ms -1");
	check_returns("import tallow.math;\nfn f() -> i64 {\n\treturn div_floor(-7, 2) + isqrt(81);\n}\n", 5);
}

/* the machine is usable after a panic in a runtime function */
static void
test_after_panic(
	void
){
	g_autoptr(TallowSuet) vm = plugin_host();
	g_autoptr(GError) error = NULL;
	GValue a = G_VALUE_INIT;
	GValue r = G_VALUE_INIT;
	gint i;

	g_assert_true(tallow_suet_load_source(vm, "p.tlw",
		"import tallow.math;\nfn f(n: i64) -> i64 {\n\treturn div_floor(10, n);\n}\n", &error));
	g_assert_no_error(error);
	g_value_init(&a, G_TYPE_INT64);
	for (i = 0; i < 3; i++) {
		g_value_set_int64(&a, 0);
		g_assert_false(tallow_suet_call(vm, "f", &a, 1, &r, &error));
		g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_PANIC);
		g_clear_error(&error);
		g_value_set_int64(&a, 5);
		g_assert_true(tallow_suet_call(vm, "f", &a, 1, &r, &error));
		g_assert_cmpint(g_value_get_int64(&r), ==, 2);
		g_value_unset(&r);
	}
}

/* memory the C side would allocate is refused before the call */
static void
test_c_memory(
	void
){
	/* one call that multiplies its argument */
	check_fails("fn f() -> i64 {\n\treturn \"aaaaaaaa\".repeat(1 << 40).len();\n}\n",
		TALLOW_SUET_ERROR_LIMIT, "memory");
	check_fails("fn f() -> i64 {\n\tlet b = \"b\".repeat(1000000);\n\treturn \"a\".repeat(100000).replace(\"a\", b).len();\n}\n",
		TALLOW_SUET_ERROR_LIMIT, "memory");
	check_fails("fn f() -> i64 {\n\treturn \"a\".repeat(4000000).split(\"\").len();\n}\n",
		TALLOW_SUET_ERROR_LIMIT, "memory");
	check_fails("fn f() -> i64 {\n\tlet b = buf_new();\n\tb.push_indent(1 << 50);\n\treturn b.len();\n}\n",
		TALLOW_SUET_ERROR_LIMIT, "memory");
	/* a Buf that grows by small steps, and many of them */
	check_fails("fn f() -> i64 {\n\tlet s = \"x\".repeat(1000000);\n\tlet b = buf_new();\n\tfor i in 0..100000 {\n"
		"\t\tb.push(s);\n\t}\n\treturn b.len();\n}\n", TALLOW_SUET_ERROR_LIMIT, "memory");
	check_fails("fn f() -> i64 {\n\tvar bs: [Buf] = [];\n\twhile true {\n\t\tbs.push(buf_new());\n\t}\n"
		"\treturn bs.len();\n}\n", TALLOW_SUET_ERROR_LIMIT, "memory");
}

/* ... and by the VM's own instructions that multiply what they are given */
static void
test_vm_memory(
	void
){
	/* one long string, many times in an array */
	check_fails("fn f() -> i64 {\n\tlet s = \"x\".repeat(1000000);\n\tvar xs: [str] = [];\n\tfor i in 0..1000 {\n"
		"\t\txs.push(s.dup());\n\t}\n\treturn xs.join(\"\").len();\n}\n", TALLOW_SUET_ERROR_LIMIT, "memory");
	/* a map holds copies of its keys */
	check_fails("fn f() -> i64 {\n\tlet s = \"x\".repeat(100000);\n\tvar m: {str: i64} = {};\n\tfor i in 0..10000 {\n"
		"\t\tm[\"${s}${i}\"] = i;\n\t}\n\treturn m.len();\n}\n", TALLOW_SUET_ERROR_LIMIT, "memory");
	/* the value stack */
	check_fails("fn deep(a: i64) -> i64 {\n\tlet b = a + 1;\n\tlet c = b + 1;\n\tlet d = c + 1;\n\tlet e = d + 1;\n"
		"\tlet g = e + 1;\n\tlet h = g + 1;\n\tlet i = h + 1;\n\tlet j = i + 1;\n\tlet k = j + 1;\n\tlet l = k + 1;\n"
		"\treturn deep(l) + b;\n}\nfn f() -> i64 {\n\treturn deep(0);\n}\n", TALLOW_SUET_ERROR_LIMIT, "memory");
}

/* what stays within the limit works, however often it is done */
static void
test_memory_within(
	void
){
	/* 100 MB in all, 2 MB at a time: the dead ones are let go */
	check_returns("fn f() -> i64 {\n\tvar n = 0;\n\tfor i in 0..50 {\n\t\tlet b = buf_new();\n\t\tb.push(\"x\".repeat(1000000));\n"
		"\t\tn += b.take().len();\n\t}\n\treturn n;\n}\n", 50000000);
	check_returns("fn f() -> i64 {\n\tlet s = \"a,b\".repeat(20000);\n\tvar n = 0;\n\tfor i in 0..20 {\n"
		"\t\tn += s.split(\",\").len() + s.replace(\",\", \"--\").len();\n\t}\n\treturn n;\n}\n", 20 * (20001 + 80000));
	check_returns("fn f() -> i64 {\n\tfor i in 0..20000 {\n\t\tlet b = buf_new();\n\t\tb.push_i64(i);\n\t}\n\treturn 7;\n}\n", 7);
}

/* the process's own standard input and timer are not the program's */
static void
test_process_state(
	void
){
	g_autoptr(TallowSuet) vm = plugin_host();
	g_autoptr(GError) error = NULL;
	GValue r = G_VALUE_INIT;

	check_returns("fn f() -> i64 {\n\tmatch read_stdin() {\n\t\tok s => return s.len(),\n\t\terr e => {\n"
		"\t\t\tif e.message.contains(\"sandbox: denied reading the standard input\") {\n\t\t\t\treturn -5;\n\t\t\t}\n"
		"\t\t\treturn -6;\n\t\t}\n\t}\n}\n", -5);
	check_fails("import tallow.fuzz;\nfn f() -> i64 {\n\tfuzz_alarm(1);\n\treturn 0;\n}\n",
		TALLOW_SUET_ERROR_DENIED, "alarm timer");
	/* the program's deferred sandbox narrows the program; the process has
	 * none and gets none */
	check_returns("fn f() -> i64 {\n\tif sandbox_apply() || sandbox_active() {\n\t\treturn 1;\n\t}\n\tsandbox_decline(\"no\");\n"
		"\treturn 2;\n}\n", 2);

	/* granted, stdin is read (it is empty in the test run) */
	tallow_suet_allow_capability(vm, "stdin");
	g_assert_true(tallow_suet_load_source(vm, "p.tlw",
		"fn f() -> i64 {\n\tmatch read_stdin() {\n\t\tok _ => return 1,\n\t\terr _ => return 2,\n\t}\n}\n", &error));
	g_assert_no_error(error);
	if (g_test_subprocess()) {
		g_assert_true(tallow_suet_call(vm, "f", NULL, 0, &r, &error));
		g_assert_cmpint(g_value_get_int64(&r), ==, 1);
		return;
	}
	g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_passed();
}

/* text that is not UTF-8 inside a structured argument of a host function */
static void
test_marshal_text(
	void
){
	sunk = 0;
	check_fails("struct S {\n\ta: own str,\n}\nextern fn boom(s: S) -> i64 = \"h_sink\";\n"
		"fn f() -> i64 {\n\treturn boom(S { a = str_from_byte(255) });\n}\n", TALLOW_SUET_ERROR_CALL, "not valid UTF-8");
	check_fails("extern fn boom(m: {str: i64}) -> i64 = \"h_sink\";\n"
		"fn f() -> i64 {\n\tvar m: {str: i64} = {};\n\tm[str_from_byte(200)] = 1;\n\treturn boom(m);\n}\n",
		TALLOW_SUET_ERROR_CALL, "not valid UTF-8");
	g_assert_cmpint(sunk, ==, 0);
	check_returns("struct S {\n\ta: own str,\n}\nextern fn boom(s: S) -> i64 = \"h_sink\";\n"
		"fn f() -> i64 {\n\treturn boom(S { a = \"h\303\251\" });\n}\n", 1);
	g_assert_cmpint(sunk, ==, 1);
}

/* a list of @n nodes given to the host */
#define LIST(n) \
	"struct Node {\n\tv: i64,\n\tnext: ?Node,\n}\nextern fn boom(n: Node) -> i64 = \"h_sink\";\n" \
	"fn f() -> i64 {\n\tvar n = Node { v = 0, next = none };\n\tfor i in 0.." n " {\n" \
	"\t\tn = Node { v = i, next = some n };\n\t}\n\treturn boom(n);\n}\n"

/* a deep value, and one whose GVariant would be far larger than itself */
static void
test_marshal_shape(
	void
){
	sunk = 0;
	check_fails(LIST("50000"), TALLOW_SUET_ERROR_CALL, "nested too deeply");
	g_assert_cmpint(sunk, ==, 0);
	check_returns(LIST("10"), 1);
	/* 200 references to one string of 1 MB */
	check_fails("extern fn boom(m: {str: [str]}) -> i64 = \"h_sink\";\n"
		"fn f() -> i64 {\n\tlet s = \"x\".repeat(1000000);\n\tvar xs: [str] = [];\n\tfor i in 0..200 {\n\t\txs.push(s.dup());\n\t}\n"
		"\tvar m: {str: [str]} = {};\n\tm[\"a\"] = xs;\n\treturn boom(m);\n}\n",
		TALLOW_SUET_ERROR_CALL, "too large for a GVariant");
	g_assert_cmpint(sunk, ==, 1);
}

/* a text cut inside a UTF-8 sequence changes case byte by byte */
static void
test_case_of_bytes(
	void
){
	check_returns("fn f() -> i64 {\n\tlet s = \"ab${str_from_byte(240)}\";\n\tif s.upper() == \"AB${str_from_byte(240)}\" &&\n"
		"\t\t\"AB${str_from_byte(226)}\".lower() == \"ab${str_from_byte(226)}\" {\n\t\treturn 1;\n\t}\n\treturn 0;\n}\n", 1);
}

/* @open @n times, @mid, @close @n times, inside a function */
static gchar *
nested_source(
	const gchar    *open,
	const gchar    *mid,
	const gchar    *close,
	guint           n
){
	GString *s;
	guint i;

	s = g_string_new("fn f() -> i64 {\n\treturn ");
	for (i = 0; i < n; i++)
		g_string_append(s, open);
	g_string_append(s, mid);
	for (i = 0; i < n; i++)
		g_string_append(s, close);
	g_string_append(s, ";\n}\n");
	return g_string_free(s, FALSE);
}

/* a source nested deeper than the compiler's stack is a compile error */
static void
test_nested_source(
	void
){
	static const gchar *shapes[][3] = {
		{ "(", "1", ")" }, { "- ", "1", "" }, { "1 + ", "1", "" }, { "[", "1", "]" }
	};
	g_autofree gchar *fine = nested_source("(", "1", ")", 200);
	guint i;

	for (i = 0; i < G_N_ELEMENTS(shapes); i++) {
		g_autoptr(TallowSuet) vm = plugin_host();
		g_autoptr(GError) error = NULL;
		g_autofree gchar *source = nested_source(shapes[i][0], shapes[i][1], shapes[i][2], 250000);

		g_assert_false(tallow_suet_load_source(vm, "p.tlw", source, &error));
		g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_COMPILE);
	}
	check_returns(fine, 1);
}

int
main(
	int     argc,
	char  **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/suet/hostile/runtime-panics", test_runtime_panics);
	g_test_add_func("/suet/hostile/after-panic", test_after_panic);
	g_test_add_func("/suet/hostile/c-memory", test_c_memory);
	g_test_add_func("/suet/hostile/vm-memory", test_vm_memory);
	g_test_add_func("/suet/hostile/memory-within", test_memory_within);
	g_test_add_func("/suet/hostile/process-state", test_process_state);
	g_test_add_func("/suet/hostile/marshal-text", test_marshal_text);
	g_test_add_func("/suet/hostile/marshal-shape", test_marshal_shape);
	g_test_add_func("/suet/hostile/case-of-bytes", test_case_of_bytes);
	g_test_add_func("/suet/hostile/nested-source", test_nested_source);
	return g_test_run();
}
