/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * test-host.c - libtallow-suet's host bindings: host modules, host
 * functions (every marshalled type, errors, `! GError`), a program loaded
 * once and called function by function, state threaded through
 * TallowSuetValue, limits and the sandbox per call, the collector and the
 * roots, re-entrancy and the output signal.
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 */

#include "tallow-suet.h"
#include "tallow-suet-private.h"
#include "tlw-test.h"

#include <string.h>

#define TEST_ERROR (g_quark_from_static_string("test-host-error"))

/* the host module the programs import */
static const gchar *HOST_MODULE =
	"module szzl;\n"
	"\n"
	"struct Track {\n"
	"\ttitle: own str,\n"
	"\tsecs: i64,\n"
	"}\n"
	"\n"
	"type Shape =\n"
	"\t| Circle { r: f64 }\n"
	"\t| Square { side: i64 };\n"
	"\n"
	"type Mode = Shuffle | Repeat;\n"
	"\n"
	"extern fn add(a: i64, b: i64) -> i64 = \"h_add\";\n"
	"extern fn half(x: f64) -> f64 = \"h_half\";\n"
	"extern fn negate(b: bool) -> bool = \"h_negate\";\n"
	"extern fn shout(s: str) -> own str = \"h_shout\";\n"
	"extern fn words(s: str) -> own [str] = \"h_words\";\n"
	"extern fn lookup(n: i64) -> own ?str = \"h_lookup\";\n"
	"extern fn track_secs(t: Track) -> i64 = \"h_track_secs\";\n"
	"extern fn make_track(title: str) -> own Track = \"h_make_track\";\n"
	"extern fn total(xs: [i64]) -> i64 = \"h_total\";\n"
	"extern fn area(s: Shape) -> f64 = \"h_area\";\n"
	"extern fn next_mode(m: Mode) -> Mode = \"h_next_mode\";\n"
	"extern fn counts() -> own {str: i64} = \"h_counts\";\n"
	"extern fn fetch(n: i64) -> i64 ! GError = \"h_fetch\";\n"
	"extern fn crash() -> i64 = \"h_crash\";\n"
	"extern fn reenter() -> i64 = \"h_reenter\";\n"
	"extern fn note(s: str) = \"h_note\";\n";

/* the plugin */
static const gchar *PLUGIN =
	"import szzl;\n"
	"\n"
	"struct State {\n"
	"\tcount: i64,\n"
	"\tseen: own [str],\n"
	"}\n"
	"\n"
	"fn init() -> own State {\n"
	"\treturn State { count = 0, seen = [] };\n"
	"}\n"
	"\n"
	"fn on_event(s: own State, ev: str) -> own State {\n"
	"\tvar st = s;\n"
	"\tst.count += 1;\n"
	"\tst.seen.push(ev.dup());\n"
	"\treturn st;\n"
	"}\n"
	"\n"
	"fn count(s: State) -> i64 {\n"
	"\treturn s.count;\n"
	"}\n"
	"\n"
	"fn scalars() -> own str {\n"
	"\tlet w = words(\"a b c\");\n"
	"\tlet l = lookup(1) ?? \"none\";\n"
	"\tlet m = lookup(2) ?? \"none\";\n"
	"\treturn \"${add(2, 40)} ${half(5.0)} ${negate(true)} ${shout(\"hi\")} ${w.len()} ${w[2]} ${l} ${m}\";\n"
	"}\n"
	"\n"
	"fn structured() -> own str {\n"
	"\tlet t = make_track(\"song\");\n"
	"\tlet n = track_secs(Track { title = \"x\", secs = 7 });\n"
	"\tlet c = counts();\n"
	"\tvar mode = \"shuffle\";\n"
	"\tmatch next_mode(Shuffle) {\n"
	"\t\tRepeat => {\n"
	"\t\t\tmode = \"repeat\";\n"
	"\t\t}\n"
	"\t\tShuffle => {}\n"
	"\t}\n"
	"\treturn \"${t.title} ${t.secs} ${n} ${total([1, 2, 3])} ${area(Square { side = 3 })} ${area(Circle { r = 1.0 })} ${c[\"x\"] ?? 0} ${mode}\";\n"
	"}\n"
	"\n"
	"fn fetched(n: i64) -> own str {\n"
	"\treturn match fetch(n) {\n"
	"\t\tok v => \"ok ${v}\",\n"
	"\t\terr e => \"err ${e.message}\",\n"
	"\t};\n"
	"}\n"
	"\n"
	"fn fetch_or_fail(n: i64) -> i64 ! GError {\n"
	"\treturn fetch(n)?;\n"
	"}\n"
	"\n"
	"fn crashes() -> i64 {\n"
	"\treturn crash();\n"
	"}\n"
	"\n"
	"fn reenters() -> i64 {\n"
	"\treturn reenter();\n"
	"}\n"
	"\n"
	"fn noted() {\n"
	"\tnote(\"x\");\n"
	"}\n"
	"\n"
	"fn sum(xs: [i64]) -> i64 {\n"
	"\tvar s = 0;\n"
	"\tfor x in xs {\n"
	"\t\ts += x;\n"
	"\t}\n"
	"\treturn s;\n"
	"}\n"
	"\n"
	"fn tags(n: i64) -> own [str] {\n"
	"\tvar out: [str] = [];\n"
	"\tfor i in 0..n {\n"
	"\t\tout.push(\"t${i}\");\n"
	"\t}\n"
	"\treturn out;\n"
	"}\n"
	"\n"
	"fn maybe(n: i64) -> ?i64 {\n"
	"\tif n > 0 {\n"
	"\t\treturn some n;\n"
	"\t}\n"
	"\treturn none;\n"
	"}\n"
	"\n"
	"fn spin(n: i64) -> i64 {\n"
	"\tvar i = 0;\n"
	"\twhile i < n {\n"
	"\t\ti += 1;\n"
	"\t}\n"
	"\treturn i;\n"
	"}\n"
	"\n"
	"fn boom() -> i64 {\n"
	"\tpanic(\"kaboom\");\n"
	"\treturn 0;\n"
	"}\n"
	"\n"
	"fn read_hostname() -> own str {\n"
	"\treturn match read_file(\"/etc/hostname\") {\n"
	"\t\tok s => \"read\".dup(),\n"
	"\t\terr e => e.message.dup(),\n"
	"\t};\n"
	"}\n"
	"\n"
	"fn home() -> own str {\n"
	"\treturn (getenv(\"HOME\") ?? \"\").dup();\n"
	"}\n"
	"\n"
	"fn speak() {\n"
	"\tprint(\"hello\");\n"
	"\tprinterr(\"oops\");\n"
	"}\n"
	"\n"
	"fn step(s: own State, ev: str) -> own (State, str) {\n"
	"\tvar st = s;\n"
	"\tst.count += 1;\n"
	"\tst.seen.push(ev.dup());\n"
	"\treturn (st, \"saw ${ev}\");\n"
	"}\n"
	"\n"
	"fn shape(n: i64) -> own Shape {\n"
	"\tif n > 0 {\n"
	"\t\treturn Circle { r = 2.5 };\n"
	"\t}\n"
	"\treturn Square { side = 4 };\n"
	"}\n"
	"\n"
	"fn tally() -> own {str: i64} {\n"
	"\tvar m: {str: i64} = {};\n"
	"\tm[\"a\"] = 1;\n"
	"\tm[\"b\"] = 2;\n"
	"\treturn m;\n"
	"}\n";

/* ---- host functions ---- */

static gint notes;

static gboolean
h_add(TallowSuet *self, const GValue *args, guint n_args, GValue *result, gpointer user_data, GError **error)
{
	(void)self; (void)user_data; (void)error;
	g_assert_cmpuint(n_args, ==, 2);
	g_assert_true(G_VALUE_HOLDS_INT64(&args[0]));
	g_value_init(result, G_TYPE_INT64);
	g_value_set_int64(result, g_value_get_int64(&args[0]) + g_value_get_int64(&args[1]));
	return TRUE;
}

static gboolean
h_half(TallowSuet *self, const GValue *args, guint n_args, GValue *result, gpointer user_data, GError **error)
{
	(void)self; (void)user_data; (void)error; (void)n_args;
	g_assert_true(G_VALUE_HOLDS_DOUBLE(&args[0]));
	g_value_init(result, G_TYPE_DOUBLE);
	g_value_set_double(result, g_value_get_double(&args[0]) / 2.0);
	return TRUE;
}

static gboolean
h_negate(TallowSuet *self, const GValue *args, guint n_args, GValue *result, gpointer user_data, GError **error)
{
	(void)self; (void)user_data; (void)error; (void)n_args;
	g_assert_true(G_VALUE_HOLDS_BOOLEAN(&args[0]));
	g_value_init(result, G_TYPE_BOOLEAN);
	g_value_set_boolean(result, !g_value_get_boolean(&args[0]));
	return TRUE;
}

static gboolean
h_shout(TallowSuet *self, const GValue *args, guint n_args, GValue *result, gpointer user_data, GError **error)
{
	(void)self; (void)user_data; (void)error; (void)n_args;
	g_assert_true(G_VALUE_HOLDS_STRING(&args[0]));
	g_value_init(result, G_TYPE_STRING);
	g_value_take_string(result, g_ascii_strup(g_value_get_string(&args[0]), -1));
	return TRUE;
}

static gboolean
h_words(TallowSuet *self, const GValue *args, guint n_args, GValue *result, gpointer user_data, GError **error)
{
	(void)self; (void)user_data; (void)error; (void)n_args;
	g_value_init(result, G_TYPE_STRV);
	g_value_take_boxed(result, g_strsplit(g_value_get_string(&args[0]), " ", -1));
	return TRUE;
}

static gboolean
h_lookup(TallowSuet *self, const GValue *args, guint n_args, GValue *result, gpointer user_data, GError **error)
{
	(void)self; (void)user_data; (void)error; (void)n_args;
	/* 1 is found, anything else is none (an unset result) */
	if (g_value_get_int64(&args[0]) == 1) {
		g_value_init(result, G_TYPE_STRING);
		g_value_set_string(result, "one");
	}
	return TRUE;
}

static gboolean
h_track_secs(TallowSuet *self, const GValue *args, guint n_args, GValue *result, gpointer user_data, GError **error)
{
	GVariant *t;
	gint64 secs;
	const gchar *title;

	(void)self; (void)user_data; (void)error; (void)n_args;
	g_assert_true(G_VALUE_HOLDS_VARIANT(&args[0]));
	t = g_value_get_variant(&args[0]);
	g_assert_cmpstr(g_variant_get_type_string(t), ==, "a{sv}");
	g_assert_true(g_variant_lookup(t, "secs", "x", &secs));
	g_assert_true(g_variant_lookup(t, "title", "&s", &title));
	g_assert_cmpstr(title, ==, "x");
	g_value_init(result, G_TYPE_INT64);
	g_value_set_int64(result, secs * 10);
	return TRUE;
}

static gboolean
h_make_track(TallowSuet *self, const GValue *args, guint n_args, GValue *result, gpointer user_data, GError **error)
{
	GVariantBuilder b;

	(void)self; (void)user_data; (void)error; (void)n_args;
	g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&b, "{sv}", "title", g_variant_new_string(g_value_get_string(&args[0])));
	g_variant_builder_add(&b, "{sv}", "secs", g_variant_new_int64(180));
	g_value_init(result, G_TYPE_VARIANT);
	g_value_set_variant(result, g_variant_builder_end(&b));
	return TRUE;
}

static gboolean
h_total(TallowSuet *self, const GValue *args, guint n_args, GValue *result, gpointer user_data, GError **error)
{
	GVariant *xs;
	gsize n;
	const gint64 *v;
	gint64 s;
	gsize i;

	(void)self; (void)user_data; (void)error; (void)n_args;
	xs = g_value_get_variant(&args[0]);
	g_assert_cmpstr(g_variant_get_type_string(xs), ==, "ax");
	v = g_variant_get_fixed_array(xs, &n, sizeof(gint64));
	s = 0;
	for (i = 0; i < n; i++)
		s += v[i];
	g_value_init(result, G_TYPE_INT64);
	g_value_set_int64(result, s);
	return TRUE;
}

static gboolean
h_area(TallowSuet *self, const GValue *args, guint n_args, GValue *result, gpointer user_data, GError **error)
{
	GVariant *s;
	const gchar *name;
	g_autoptr(GVariant) fields = NULL;
	gdouble r;
	gint64 side;

	(void)self; (void)user_data; (void)error; (void)n_args;
	s = g_value_get_variant(&args[0]);
	g_assert_cmpstr(g_variant_get_type_string(s), ==, "(sv)");
	g_variant_get(s, "(&sv)", &name, &fields);
	g_value_init(result, G_TYPE_DOUBLE);
	if (strcmp(name, "Circle") == 0) {
		g_assert_true(g_variant_lookup(fields, "r", "d", &r));
		g_value_set_double(result, 3.0 * r * r);
	} else {
		g_assert_cmpstr(name, ==, "Square");
		g_assert_true(g_variant_lookup(fields, "side", "x", &side));
		g_value_set_double(result, (gdouble)(side * side));
	}
	return TRUE;
}

static gboolean
h_next_mode(TallowSuet *self, const GValue *args, guint n_args, GValue *result, gpointer user_data, GError **error)
{
	(void)self; (void)user_data; (void)error; (void)n_args;
	/* a Tallow enum is its variant's name */
	g_assert_cmpstr(g_value_get_string(&args[0]), ==, "Shuffle");
	g_value_init(result, G_TYPE_STRING);
	g_value_set_string(result, "Repeat");
	return TRUE;
}

static gboolean
h_counts(TallowSuet *self, const GValue *args, guint n_args, GValue *result, gpointer user_data, GError **error)
{
	(void)self; (void)user_data; (void)error; (void)n_args; (void)args;
	g_value_init(result, G_TYPE_VARIANT);
	g_value_set_variant(result, g_variant_new_parsed("{'x': @x 5, 'y': 6}"));
	return TRUE;
}

static gboolean
h_fetch(TallowSuet *self, const GValue *args, guint n_args, GValue *result, gpointer user_data, GError **error)
{
	(void)self; (void)user_data; (void)n_args;
	if (g_value_get_int64(&args[0]) < 0) {
		g_set_error(error, TEST_ERROR, 7, "no track %" G_GINT64_FORMAT, g_value_get_int64(&args[0]));
		return FALSE;
	}
	g_value_init(result, G_TYPE_INT);
	g_value_set_int(result, (gint)g_value_get_int64(&args[0]) * 2);
	return TRUE;
}

static gboolean
h_crash(TallowSuet *self, const GValue *args, guint n_args, GValue *result, gpointer user_data, GError **error)
{
	(void)self; (void)user_data; (void)n_args; (void)args; (void)result;
	g_set_error_literal(error, TEST_ERROR, 9, "the host gave up");
	return FALSE;
}

static gboolean
h_reenter(TallowSuet *self, const GValue *args, guint n_args, GValue *result, gpointer user_data, GError **error)
{
	g_autoptr(GError) inner = NULL;
	gint status;

	(void)user_data; (void)n_args; (void)args; (void)error;
	/* calling back into the machine that called us is refused */
	g_assert_false(tallow_suet_call(self, "spin", NULL, 0, NULL, &inner));
	g_assert_error(inner, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_BUSY);
	g_clear_error(&inner);
	g_assert_false(tallow_suet_run_source(self, "x.tlw", "fn main() {\n}\n", NULL, &status, &inner));
	g_assert_error(inner, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_BUSY);
	g_value_init(result, G_TYPE_INT64);
	g_value_set_int64(result, 1);
	return TRUE;
}

static gboolean
h_note(TallowSuet *self, const GValue *args, guint n_args, GValue *result, gpointer user_data, GError **error)
{
	(void)self; (void)n_args; (void)args; (void)result; (void)error;
	(*(gint *)user_data)++;
	return TRUE;
}

static void
count_destroy(
	gpointer    data
){
	(*(gint *)data) += 100;
}

/* a host with the module and every function bound, the plugin loaded */
static TallowSuet *
make_host(
	void
){
	TallowSuet *vm;
	g_autoptr(GError) error = NULL;

	vm = tallow_suet_new();
	tallow_suet_set_std_dir(vm, TLW_TEST_SRCDIR "/std");
	tallow_suet_add_module_source(vm, "szzl", HOST_MODULE);
	tallow_suet_add_host_function(vm, "h_add", h_add, NULL, NULL);
	tallow_suet_add_host_function(vm, "h_half", h_half, NULL, NULL);
	tallow_suet_add_host_function(vm, "h_negate", h_negate, NULL, NULL);
	tallow_suet_add_host_function(vm, "h_shout", h_shout, NULL, NULL);
	tallow_suet_add_host_function(vm, "h_words", h_words, NULL, NULL);
	tallow_suet_add_host_function(vm, "h_lookup", h_lookup, NULL, NULL);
	tallow_suet_add_host_function(vm, "h_track_secs", h_track_secs, NULL, NULL);
	tallow_suet_add_host_function(vm, "h_make_track", h_make_track, NULL, NULL);
	tallow_suet_add_host_function(vm, "h_total", h_total, NULL, NULL);
	tallow_suet_add_host_function(vm, "h_area", h_area, NULL, NULL);
	tallow_suet_add_host_function(vm, "h_next_mode", h_next_mode, NULL, NULL);
	tallow_suet_add_host_function(vm, "h_counts", h_counts, NULL, NULL);
	tallow_suet_add_host_function(vm, "h_fetch", h_fetch, NULL, NULL);
	tallow_suet_add_host_function(vm, "h_crash", h_crash, NULL, NULL);
	tallow_suet_add_host_function(vm, "h_reenter", h_reenter, NULL, NULL);
	tallow_suet_add_host_function(vm, "h_note", h_note, &notes, count_destroy);
	if (!tallow_suet_load_source(vm, "plugin.tlw", PLUGIN, &error))
		g_error("load: %s", error->message);
	return vm;
}

/* call a function with no arguments returning a string */
static gchar *
call_str(
	TallowSuet     *vm,
	const gchar    *name
){
	GValue r = G_VALUE_INIT;
	g_autoptr(GError) error = NULL;
	gchar *s;

	if (!tallow_suet_call(vm, name, NULL, 0, &r, &error))
		g_error("%s: %s", name, error->message);
	g_assert_true(G_VALUE_HOLDS_STRING(&r));
	s = g_value_dup_string(&r);
	g_value_unset(&r);
	return s;
}

static void
test_load(
	void
){
	g_autoptr(TallowSuet) vm = make_host();
	g_auto(GStrv) names = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(TallowSuet) bad = tallow_suet_new();

	g_assert_true(tallow_suet_is_loaded(vm));
	g_assert_true(tallow_suet_has_function(vm, "on_event"));
	g_assert_false(tallow_suet_has_function(vm, "nope"));
	/* host module functions are not the program's */
	g_assert_false(tallow_suet_has_function(vm, "add"));
	names = tallow_suet_list_functions(vm);
	g_assert_true(g_strv_contains((const gchar * const *)names, "init"));
	g_assert_true(g_strv_contains((const gchar * const *)names, "spin"));

	/* a program with errors: COMPILE, nothing loaded */
	tallow_suet_set_std_dir(bad, TLW_TEST_SRCDIR "/std");
	g_assert_false(tallow_suet_load_source(bad, "bad.tlw", "fn f() -> i64 {\n\treturn \"x\";\n}\n", &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_COMPILE);
	g_assert_false(tallow_suet_is_loaded(bad));
	g_clear_error(&error);
	g_assert_false(tallow_suet_call(bad, "f", NULL, 0, NULL, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_NOT_LOADED);
	g_clear_error(&error);
	g_assert_false(tallow_suet_call(vm, "nope", NULL, 0, NULL, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_NOT_FOUND);

	/* a host extern whose symbol is not bound is plain foreign C: refused
	 * by the sandbox like any other */
	g_clear_error(&error);
	tallow_suet_unload(vm);
	g_assert_false(tallow_suet_is_loaded(vm));
}

static void
test_host_scalars(
	void
){
	g_autoptr(TallowSuet) vm = make_host();
	g_autofree gchar *s = call_str(vm, "scalars");

	g_assert_cmpstr(s, ==, "42 2.5 false HI 3 c one none");
}

static void
test_host_structured(
	void
){
	g_autoptr(TallowSuet) vm = make_host();
	g_autofree gchar *s = call_str(vm, "structured");

	g_assert_cmpstr(s, ==, "song 180 70 6 9 3 5 repeat");
}

static void
test_host_errors(
	void
){
	g_autoptr(TallowSuet) vm = make_host();
	g_autoptr(GError) error = NULL;
	GValue a = G_VALUE_INIT;
	GValue r = G_VALUE_INIT;
	g_autofree gchar *ok = NULL;
	g_autofree gchar *bad = NULL;

	/* a `! GError` extern: the program handles the host's error */
	g_value_init(&a, G_TYPE_INT64);
	g_value_set_int64(&a, 4);
	g_assert_true(tallow_suet_call(vm, "fetched", &a, 1, &r, &error));
	ok = g_value_dup_string(&r);
	g_assert_cmpstr(ok, ==, "ok 8");
	g_value_unset(&r);
	g_value_set_int64(&a, -1);
	g_assert_true(tallow_suet_call(vm, "fetched", &a, 1, &r, &error));
	bad = g_value_dup_string(&r);
	g_assert_cmpstr(bad, ==, "err no track -1");
	g_value_unset(&r);

	/* propagated with `?`: the call fails with the host's domain and code */
	g_assert_false(tallow_suet_call(vm, "fetch_or_fail", &a, 1, &r, &error));
	g_assert_error(error, TEST_ERROR, 7);
	g_clear_error(&error);

	/* a non-fallible extern whose host function fails ends the call with
	 * the host's own error */
	g_assert_false(tallow_suet_call(vm, "crashes", NULL, 0, &r, &error));
	g_assert_error(error, TEST_ERROR, 9);
	g_clear_error(&error);

	/* the machine still works */
	g_value_set_int64(&a, 10);
	g_assert_true(tallow_suet_call(vm, "spin", &a, 1, &r, &error));
	g_assert_cmpint(g_value_get_int64(&r), ==, 10);
	g_value_unset(&r);
	g_value_unset(&a);
}

static void
test_call_args(
	void
){
	g_autoptr(TallowSuet) vm = make_host();
	g_autoptr(GError) error = NULL;
	GValue a = G_VALUE_INIT;
	GValue r = G_VALUE_INIT;
	gchar **sv;

	/* [i64] from a GVariant, an i64 result */
	g_value_init(&a, G_TYPE_VARIANT);
	g_value_set_variant(&a, g_variant_new_parsed("[@x 1, 2, 3, 4]"));
	g_assert_true(tallow_suet_call(vm, "sum", &a, 1, &r, &error));
	g_assert_true(G_VALUE_HOLDS_INT64(&r));
	g_assert_cmpint(g_value_get_int64(&r), ==, 10);
	g_value_unset(&r);
	g_value_unset(&a);

	/* an int of another GType is transformed; [str] comes back as a GStrv */
	g_value_init(&a, G_TYPE_INT);
	g_value_set_int(&a, 3);
	g_assert_true(tallow_suet_call(vm, "tags", &a, 1, &r, &error));
	g_assert_true(G_VALUE_HOLDS(&r, G_TYPE_STRV));
	sv = g_value_get_boxed(&r);
	g_assert_cmpuint(g_strv_length(sv), ==, 3);
	g_assert_cmpstr(sv[2], ==, "t2");
	g_value_unset(&r);

	/* the same result as a GVariant on request */
	g_value_init(&r, G_TYPE_VARIANT);
	g_assert_true(tallow_suet_call(vm, "tags", &a, 1, &r, &error));
	g_assert_cmpstr(g_variant_get_type_string(g_value_get_variant(&r)), ==, "as");
	g_value_unset(&r);

	/* ?i64: none leaves the result unset */
	g_assert_true(tallow_suet_call(vm, "maybe", &a, 1, &r, &error));
	g_assert_cmpint(g_value_get_int64(&r), ==, 3);
	g_value_unset(&r);
	g_value_set_int(&a, 0);
	g_assert_true(tallow_suet_call(vm, "maybe", &a, 1, &r, &error));
	g_assert_false(G_IS_VALUE(&r));

	/* the wrong count, the wrong type */
	g_assert_false(tallow_suet_call(vm, "maybe", NULL, 0, &r, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS);
	g_clear_error(&error);
	g_value_unset(&a);
	g_value_init(&a, G_TYPE_STRING);
	g_value_set_string(&a, "three");
	g_assert_false(tallow_suet_call(vm, "maybe", &a, 1, &r, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS);
	g_assert_nonnull(strstr(error->message, "expected i64"));
	g_clear_error(&error);
	g_value_unset(&a);
	g_value_init(&a, G_TYPE_VARIANT);
	g_value_set_variant(&a, g_variant_new_parsed("['x']"));
	g_assert_false(tallow_suet_call(vm, "sum", &a, 1, &r, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS);
	g_value_unset(&a);
}

/* state threaded through calls as a TallowSuetValue, kept alive by the
 * collector while the host holds it */
static void
test_state(
	void
){
	g_autoptr(TallowSuet) vm = make_host();
	g_autoptr(GError) error = NULL;
	GValue st = G_VALUE_INIT;
	GValue args[2] = { G_VALUE_INIT, G_VALUE_INIT };
	GValue r = G_VALUE_INIT;
	g_autoptr(GVariant) v = NULL;
	TallowSuetValue *val;
	gint64 secs;
	gint64 live_before;
	gint64 live_held;
	gint64 live_after;
	guint i;
	const gchar *events[] = { "play", "pause", "skip" };

	live_before = _tallow_suet_heap_live(vm, TRUE);
	g_assert_true(tallow_suet_call(vm, "init", NULL, 0, &st, &error));
	g_assert_true(G_VALUE_HOLDS(&st, TALLOW_TYPE_SUET_VALUE));
	val = g_value_get_boxed(&st);
	g_assert_cmpstr(tallow_suet_value_get_type_name(val), ==, "State");
	g_assert_true(tallow_suet_value_get_suet(val) == vm);

	for (i = 0; i < G_N_ELEMENTS(events); i++) {
		g_value_init(&args[0], TALLOW_TYPE_SUET_VALUE);
		g_value_copy(&st, &args[0]);
		g_value_init(&args[1], G_TYPE_STRING);
		g_value_set_string(&args[1], events[i]);
		g_value_unset(&st);
		g_assert_true(tallow_suet_call(vm, "on_event", args, 2, &st, &error));
		g_value_unset(&args[0]);
		g_value_unset(&args[1]);
		/* collect between calls: the held state survives */
		(void)_tallow_suet_heap_live(vm, TRUE);
	}
	g_assert_true(tallow_suet_call(vm, "count", &st, 1, &r, &error));
	g_assert_cmpint(g_value_get_int64(&r), ==, 3);
	g_value_unset(&r);

	/* its GVariant form */
	v = tallow_suet_value_to_variant(g_value_get_boxed(&st), &error);
	g_assert_no_error(error);
	g_assert_cmpstr(g_variant_get_type_string(v), ==, "a{sv}");
	g_assert_true(g_variant_lookup(v, "count", "x", &secs));
	g_assert_cmpint(secs, ==, 3);

	/* a GVariant of the right shape stands in for a State */
	g_value_init(&args[0], G_TYPE_VARIANT);
	g_value_set_variant(&args[0], v);
	g_assert_true(tallow_suet_call(vm, "count", args, 1, &r, &error));
	g_assert_cmpint(g_value_get_int64(&r), ==, 3);
	g_value_unset(&r);
	g_value_unset(&args[0]);

	/* a value of the wrong type: a [str] asked for as a TallowSuetValue */
	g_value_init(&args[1], G_TYPE_INT64);
	g_value_set_int64(&args[1], 2);
	g_value_init(&args[0], TALLOW_TYPE_SUET_VALUE);
	g_assert_true(tallow_suet_call(vm, "tags", &args[1], 1, &args[0], &error));
	g_value_unset(&args[1]);
	g_assert_cmpstr(tallow_suet_value_get_type_name(g_value_get_boxed(&args[0])), ==, "[str]");
	g_assert_false(tallow_suet_call(vm, "count", args, 1, &r, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS);
	g_clear_error(&error);
	g_value_unset(&args[0]);

	/* releasing the last reference lets the collector free the state */
	live_held = _tallow_suet_heap_live(vm, TRUE);
	g_assert_cmpint(live_held, >, live_before);
	g_value_unset(&st);
	live_after = _tallow_suet_heap_live(vm, TRUE);
	g_assert_cmpint(live_after, <, live_held);
	g_assert_cmpint(live_after, ==, live_before);
}

/* the signatures of the entry functions (0.25.1) */
static void
test_signature(
	void
){
	g_autoptr(TallowSuet) vm = make_host();
	g_autoptr(TallowSuet) none = tallow_suet_new();
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) names = NULL;
	g_auto(GStrv) types = NULL;
	g_autofree gchar *result = NULL;
	gboolean fallible;

	g_assert_true(tallow_suet_get_function_signature(vm, "on_event", &names, &types, &result, &fallible, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(g_strv_length(names), ==, 2);
	g_assert_cmpstr(names[0], ==, "s");
	g_assert_cmpstr(names[1], ==, "ev");
	g_assert_cmpstr(types[0], ==, "State");
	g_assert_cmpstr(types[1], ==, "str");
	g_assert_cmpstr(result, ==, "State");
	g_assert_false(fallible);
	g_clear_pointer(&names, g_strfreev);
	g_clear_pointer(&types, g_strfreev);
	g_clear_pointer(&result, g_free);

	/* `! GError`: the success type, and fallible */
	g_assert_true(tallow_suet_get_function_signature(vm, "fetch_or_fail", &names, &types, &result, &fallible, &error));
	g_assert_cmpstr(types[0], ==, "i64");
	g_assert_cmpstr(result, ==, "i64");
	g_assert_true(fallible);
	g_clear_pointer(&names, g_strfreev);
	g_clear_pointer(&types, g_strfreev);
	g_clear_pointer(&result, g_free);

	/* no parameters, no result; every out argument is optional */
	g_assert_true(tallow_suet_get_function_signature(vm, "noted", &names, NULL, &result, NULL, &error));
	g_assert_cmpuint(g_strv_length(names), ==, 0);
	g_assert_cmpstr(result, ==, "()");
	g_assert_true(tallow_suet_get_function_signature(vm, "maybe", NULL, NULL, NULL, NULL, &error));
	g_clear_pointer(&result, g_free);
	g_assert_true(tallow_suet_get_function_signature(vm, "maybe", NULL, &types, &result, NULL, &error));
	g_assert_cmpstr(result, ==, "?i64");
	g_assert_cmpstr(types[0], ==, "i64");

	g_assert_false(tallow_suet_get_function_signature(vm, "add", NULL, NULL, NULL, NULL, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(tallow_suet_get_function_signature(none, "init", NULL, NULL, NULL, NULL, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_NOT_LOADED);
}

/* a value's parts as values of their own, and a value from a GVariant
 * without a call (0.25.1) */
static void
test_value_parts(
	void
){
	g_autoptr(TallowSuet) vm = make_host();
	g_autoptr(GError) error = NULL;
	GValue args[2] = { G_VALUE_INIT, G_VALUE_INIT };
	GValue r = G_VALUE_INIT;
	TallowSuetValue *pair;
	g_autoptr(TallowSuetValue) st = NULL;
	g_autoptr(TallowSuetValue) msg = NULL;
	g_autoptr(TallowSuetValue) count = NULL;
	g_autoptr(TallowSuetValue) seen = NULL;
	g_autoptr(TallowSuetValue) first = NULL;
	g_autoptr(TallowSuetValue) sh = NULL;
	g_autoptr(TallowSuetValue) radius = NULL;
	g_autoptr(TallowSuetValue) map = NULL;
	g_autoptr(TallowSuetValue) entry = NULL;
	g_autoptr(TallowSuetValue) restored = NULL;
	g_autoptr(TallowSuetValue) bad = NULL;
	g_autoptr(GVariant) v = NULL;
	g_autofree gchar *variant = NULL;
	gint64 live_before;
	gint64 live_held;

	live_before = _tallow_suet_heap_live(vm, TRUE);

	/* a (State, str) result split into its state and its message */
	g_assert_true(tallow_suet_call(vm, "init", NULL, 0, &args[0], &error));
	g_value_init(&args[1], G_TYPE_STRING);
	g_value_set_string(&args[1], "play");
	g_assert_true(tallow_suet_call(vm, "step", args, 2, &r, &error));
	g_assert_no_error(error);
	g_value_unset(&args[0]);
	g_value_unset(&args[1]);
	pair = g_value_get_boxed(&r);
	g_assert_cmpstr(tallow_suet_value_get_type_name(pair), ==, "(State, str)");
	g_assert_cmpint(tallow_suet_value_get_length(pair, &error), ==, 2);
	st = tallow_suet_value_get_child(pair, "0", &error);
	g_assert_no_error(error);
	msg = tallow_suet_value_get_child(pair, "1", &error);
	g_assert_cmpstr(tallow_suet_value_get_type_name(st), ==, "State");
	g_assert_cmpstr(tallow_suet_value_get_type_name(msg), ==, "str");
	v = tallow_suet_value_to_variant(msg, &error);
	g_assert_cmpstr(g_variant_get_string(v, NULL), ==, "saw play");
	g_clear_pointer(&v, g_variant_unref);
	/* the parts outlive the pair: they are roots of their own */
	g_value_unset(&r);
	(void)_tallow_suet_heap_live(vm, TRUE);
	g_value_init(&args[0], TALLOW_TYPE_SUET_VALUE);
	g_value_set_boxed(&args[0], st);
	g_assert_true(tallow_suet_call(vm, "count", args, 1, &r, &error));
	g_assert_cmpint(g_value_get_int64(&r), ==, 1);
	g_value_unset(&r);
	g_value_unset(&args[0]);

	/* struct fields by name and by position, array elements by index */
	g_assert_cmpint(tallow_suet_value_get_length(st, &error), ==, 2);
	count = tallow_suet_value_get_child(st, "count", &error);
	g_assert_cmpstr(tallow_suet_value_get_type_name(count), ==, "i64");
	seen = tallow_suet_value_get_child(st, "1", &error);
	g_assert_cmpstr(tallow_suet_value_get_type_name(seen), ==, "[str]");
	g_assert_cmpint(tallow_suet_value_get_length(seen, &error), ==, 1);
	first = tallow_suet_value_get_child(seen, "0", &error);
	v = tallow_suet_value_to_variant(first, &error);
	g_assert_cmpstr(g_variant_get_string(v, NULL), ==, "play");
	g_clear_pointer(&v, g_variant_unref);

	/* no such part */
	g_assert_null(tallow_suet_value_get_child(st, "nope", &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS);
	g_assert_nonnull(strstr(error->message, "no field nope"));
	g_clear_error(&error);
	g_assert_null(tallow_suet_value_get_child(seen, "3", &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS);
	g_clear_error(&error);
	g_assert_null(tallow_suet_value_get_child(count, "0", &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS);
	g_clear_error(&error);
	g_assert_cmpint(tallow_suet_value_get_length(count, &error), ==, -1);
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS);
	g_clear_error(&error);

	/* a sum: its variant, then the payload's fields */
	g_value_init(&args[0], G_TYPE_INT64);
	g_value_set_int64(&args[0], 1);
	g_value_init(&r, TALLOW_TYPE_SUET_VALUE);
	g_assert_true(tallow_suet_call(vm, "shape", args, 1, &r, &error));
	g_value_unset(&args[0]);
	sh = g_value_dup_boxed(&r);
	g_value_unset(&r);
	variant = tallow_suet_value_dup_variant_name(sh, &error);
	g_assert_cmpstr(variant, ==, "Circle");
	radius = tallow_suet_value_get_child(sh, "r", &error);
	g_assert_no_error(error);
	v = tallow_suet_value_to_variant(radius, &error);
	g_assert_cmpfloat(g_variant_get_double(v), ==, 2.5);
	g_clear_pointer(&v, g_variant_unref);
	g_assert_null(tallow_suet_value_dup_variant_name(st, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS);
	g_clear_error(&error);

	/* a map's entries by key */
	g_value_init(&r, TALLOW_TYPE_SUET_VALUE);
	g_assert_true(tallow_suet_call(vm, "tally", NULL, 0, &r, &error));
	map = g_value_dup_boxed(&r);
	g_value_unset(&r);
	g_assert_cmpint(tallow_suet_value_get_length(map, &error), ==, 2);
	entry = tallow_suet_value_get_child(map, "b", &error);
	v = tallow_suet_value_to_variant(entry, &error);
	g_assert_cmpint(g_variant_get_int64(v), ==, 2);
	g_clear_pointer(&v, g_variant_unref);

	/* a State from a GVariant, no call needed */
	restored = tallow_suet_value_new_from_variant(vm, "State",
		g_variant_new_parsed("{'count': <int64 41>, 'seen': <@as ['x']>}"), &error);
	g_assert_no_error(error);
	g_assert_cmpstr(tallow_suet_value_get_type_name(restored), ==, "State");
	g_value_init(&args[0], TALLOW_TYPE_SUET_VALUE);
	g_value_set_boxed(&args[0], restored);
	g_assert_true(tallow_suet_call(vm, "count", args, 1, &r, &error));
	g_assert_cmpint(g_value_get_int64(&r), ==, 41);
	g_value_unset(&r);
	g_value_unset(&args[0]);
	/* a GVariant of the wrong form, a type the program never passes */
	bad = tallow_suet_value_new_from_variant(vm, "State", g_variant_new_int64(1), &error);
	g_assert_null(bad);
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS);
	g_clear_error(&error);
	bad = tallow_suet_value_new_from_variant(vm, "Nope", g_variant_new_int64(1), &error);
	g_assert_null(bad);
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* every part released: the heap is back to where it started */
	live_held = _tallow_suet_heap_live(vm, TRUE);
	g_assert_cmpint(live_held, >, live_before);
	g_clear_pointer(&st, tallow_suet_value_unref);
	g_clear_pointer(&msg, tallow_suet_value_unref);
	g_clear_pointer(&count, tallow_suet_value_unref);
	g_clear_pointer(&seen, tallow_suet_value_unref);
	g_clear_pointer(&first, tallow_suet_value_unref);
	g_clear_pointer(&sh, tallow_suet_value_unref);
	g_clear_pointer(&radius, tallow_suet_value_unref);
	g_clear_pointer(&map, tallow_suet_value_unref);
	g_clear_pointer(&entry, tallow_suet_value_unref);
	g_clear_pointer(&restored, tallow_suet_value_unref);
	g_assert_cmpint(_tallow_suet_heap_live(vm, TRUE), ==, live_before);

	/* after another load the old values are refused */
	g_assert_true(tallow_suet_call(vm, "init", NULL, 0, &r, &error));
	g_assert_true(tallow_suet_load_source(vm, "plugin.tlw", PLUGIN, &error));
	g_assert_null(tallow_suet_value_get_child(g_value_get_boxed(&r), "count", &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_NOT_LOADED);
	g_value_unset(&r);
}

/* a value of an earlier program or another host is refused */
static void
test_value_ownership(
	void
){
	g_autoptr(TallowSuet) vm = make_host();
	g_autoptr(TallowSuet) other = make_host();
	g_autoptr(GError) error = NULL;
	GValue st = G_VALUE_INIT;
	GValue r = G_VALUE_INIT;
	g_autoptr(GVariant) v = NULL;

	g_assert_true(tallow_suet_call(vm, "init", NULL, 0, &st, &error));
	g_assert_false(tallow_suet_call(other, "count", &st, 1, &r, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS);
	g_clear_error(&error);
	g_assert_true(tallow_suet_load_source(vm, "plugin.tlw", PLUGIN, &error));
	g_assert_false(tallow_suet_call(vm, "count", &st, 1, &r, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS);
	g_assert_nonnull(strstr(error->message, "loaded before"));
	g_clear_error(&error);
	v = tallow_suet_value_to_variant(g_value_get_boxed(&st), &error);
	g_assert_null(v);
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_NOT_LOADED);
	g_value_unset(&st);
}

/* limits apply per call, and a failed call leaves the machine usable */
static void
test_limits(
	void
){
	g_autoptr(TallowSuet) vm = make_host();
	g_autoptr(GError) error = NULL;
	GValue a = G_VALUE_INIT;
	GValue r = G_VALUE_INIT;
	guint i;

	tallow_suet_set_max_steps(vm, 2000);
	g_value_init(&a, G_TYPE_INT64);
	g_value_set_int64(&a, 100);
	/* many small calls: the step count starts again each time */
	for (i = 0; i < 20; i++) {
		g_assert_true(tallow_suet_call(vm, "spin", &a, 1, &r, &error));
		g_value_unset(&r);
	}
	g_value_set_int64(&a, 100000);
	g_assert_false(tallow_suet_call(vm, "spin", &a, 1, &r, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_LIMIT);
	g_clear_error(&error);
	g_assert_false(tallow_suet_call(vm, "boom", NULL, 0, &r, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_PANIC);
	g_assert_nonnull(strstr(error->message, "kaboom"));
	g_clear_error(&error);
	g_value_set_int64(&a, 5);
	g_assert_true(tallow_suet_call(vm, "spin", &a, 1, &r, &error));
	g_assert_cmpint(g_value_get_int64(&r), ==, 5);
	g_value_unset(&r);
	g_value_unset(&a);
}

/* the sandbox applies inside a call; bound host functions are allowed */
static void
test_sandbox(
	void
){
	g_autoptr(TallowSuet) vm = make_host();
	g_autoptr(GError) error = NULL;
	GValue r = G_VALUE_INIT;
	g_autofree gchar *s = NULL;

	tallow_suet_set_sandbox(vm, TRUE);
	/* a fallible request: the program gets the denial as an error value */
	g_assert_true(tallow_suet_call(vm, "read_hostname", NULL, 0, &r, &error));
	s = g_value_dup_string(&r);
	g_assert_nonnull(strstr(s, "sandbox: denied reading /etc/hostname"));
	g_value_unset(&r);
	/* one that cannot fail ends the call */
	g_assert_false(tallow_suet_call(vm, "home", NULL, 0, &r, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_DENIED);
	g_clear_error(&error);
	/* host functions need no capability */
	g_free(s);
	s = call_str(vm, "scalars");
	g_assert_cmpstr(s, ==, "42 2.5 false HI 3 c one none");
	tallow_suet_allow_capability(vm, "env:HOME");
	g_assert_true(tallow_suet_call(vm, "home", NULL, 0, &r, &error));
	g_value_unset(&r);
}

/* a program that declares `uses` calls host functions without `ffi`; an
 * extern of a host module whose symbol is not bound is foreign C */
static void
test_uses_and_unbound(
	void
){
	g_autoptr(TallowSuet) vm = make_host();
	g_autoptr(TallowSuet) unbound = tallow_suet_new();
	g_autoptr(GError) error = NULL;
	GValue r = G_VALUE_INIT;
	const gchar *src = "uses env;\nimport szzl;\n\nfn f() -> i64 {\n\treturn add(1, 2);\n}\n";

	g_assert_true(tallow_suet_load_source(vm, "uses.tlw", src, &error));
	g_assert_no_error(error);
	g_assert_true(tallow_suet_call(vm, "f", NULL, 0, &r, &error));
	g_assert_cmpint(g_value_get_int64(&r), ==, 3);
	g_value_unset(&r);

	tallow_suet_set_std_dir(unbound, TLW_TEST_SRCDIR "/std");
	tallow_suet_add_module_source(unbound, "szzl", HOST_MODULE);
	tallow_suet_set_sandbox(unbound, TRUE);
	g_assert_true(tallow_suet_load_source(unbound, "plain.tlw", src + strlen("uses env;\n"), &error));
	g_assert_false(tallow_suet_call(unbound, "f", NULL, 0, &r, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_DENIED);
	g_assert_nonnull(strstr(error->message, "h_add"));
}

static void
test_reentrancy(
	void
){
	g_autoptr(TallowSuet) vm = make_host();
	g_autoptr(GError) error = NULL;
	GValue r = G_VALUE_INIT;

	g_assert_true(tallow_suet_call(vm, "reenters", NULL, 0, &r, &error));
	g_assert_cmpint(g_value_get_int64(&r), ==, 1);
	g_value_unset(&r);
}

/* everything a host function may try that ends, replaces or resets what is
 * running: none may take the program, its machine, the session or a setting
 * from under the call (the borrow checker makes the host hold references of
 * its own, the `busy` flag refuses or puts off the rest) */
static gboolean
h_pull_the_rug(
	TallowSuet     *suet,
	const GValue   *args,
	guint           n_args,
	GValue         *result,
	gpointer        data,
	GError        **error
){
	g_autoptr(GError) local_error = NULL;

	(void)args;
	(void)n_args;
	(void)error;
	*(guint *)data += 1;
	tallow_suet_unload(suet);
	g_assert_true(tallow_suet_is_loaded(suet));
	g_assert_false(tallow_suet_load_source(suet, "other.tlw", "fn other() -> i64 {\n\treturn 2;\n}\n", &local_error));
	g_assert_error(local_error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_BUSY);
	g_clear_error(&local_error);
	g_assert_false(tallow_suet_eval(suet, "1 + 1", &local_error));
	g_assert_error(local_error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_BUSY);
	/* these free what they replace, and drop the session */
	tallow_suet_reset(suet);
	tallow_suet_set_std_dir(suet, TLW_TEST_SRCDIR "/std");
	tallow_suet_add_module_source(suet, "rug", "module rug;\nextern fn pull() -> i64 = \"h_rug\";\n");
	tallow_suet_add_include_dir(suet, "/nonexistent");
	g_value_init(result, G_TYPE_INT64);
	g_value_set_int64(result, 7);
	return TRUE;
}

static void
test_unload_inside(
	void
){
	g_autoptr(TallowSuet) vm = tallow_suet_new();
	g_autoptr(TallowSuetTask) task = NULL;
	g_autoptr(GError) error = NULL;
	GValue r = G_VALUE_INIT;
	guint pulls = 0;
	gint status;
	const gchar *src =
		"import rug;\n"
		"fn go(n: i64) -> own str {\n"
		"\tvar out: [str] = [];\n"
		"\tfor i in 0..n {\n"
		"\t\tout.push(\"${i}:${rug.pull()}\");\n"
		"\t}\n"
		"\treturn out.join(\" \");\n"
		"}\n"
		"fn twice() -> own str {\n"
		"\treturn go(2);\n"
		"}\n"
		"fn main() {\n"
		"\tprint(go(1));\n"
		"}\n";

	tallow_suet_set_std_dir(vm, TLW_TEST_SRCDIR "/std");
	tallow_suet_add_module_source(vm, "rug", "module rug;\nextern fn pull() -> i64 = \"h_rug\";\n");
	tallow_suet_add_host_function(vm, "h_rug", h_pull_the_rug, &pulls, NULL);
	g_assert_true(tallow_suet_load_source(vm, "rugged.tlw", src, &error));
	g_assert_no_error(error);

	/* from a call */
	g_assert_true(tallow_suet_call(vm, "twice", NULL, 0, &r, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(g_value_get_string(&r), ==, "0:7 1:7");
	g_value_unset(&r);
	g_assert_cmpuint(pulls, ==, 2);

	/* from a task's slice */
	task = tallow_suet_begin_call(vm, "twice", NULL, 0, &error);
	g_assert_no_error(error);
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_DONE);
	g_assert_no_error(error);
	g_assert_cmpuint(pulls, ==, 4);

	/* from an input of the session, and from a whole run */
	g_assert_true(tallow_suet_eval(vm, "import rug", &error));
	g_assert_true(tallow_suet_eval(vm, "rug.pull()", &error));
	g_assert_no_error(error);
	g_assert_true(tallow_suet_eval(vm, "1 + 1", &error));
	g_assert_true(tallow_suet_run_source(vm, "rugged.tlw", src, NULL, &status, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(pulls, ==, 6);

	/* between calls it really goes, and another takes its place */
	tallow_suet_unload(vm);
	g_assert_false(tallow_suet_is_loaded(vm));
	g_assert_true(tallow_suet_load_source(vm, "rugged.tlw", src, &error));
	g_assert_true(tallow_suet_call(vm, "twice", NULL, 0, &r, &error));
	g_assert_no_error(error);
	g_value_unset(&r);
}

/* collect ::output into a string */
static void
on_output(
	TallowSuet     *vm,
	const gchar    *text,
	gboolean        is_error,
	gpointer        data
){
	(void)vm;
	g_string_append_printf((GString *)data, "%s:%s", is_error ? "err" : "out", text);
}

static void
test_output_and_destroy(
	void
){
	TallowSuet *vm;
	g_autoptr(GError) error = NULL;
	g_autoptr(GString) out = g_string_new(NULL);
	gint status;

	notes = 0;
	vm = make_host();
	g_signal_connect(vm, "output", G_CALLBACK(on_output), out);
	g_assert_true(tallow_suet_call(vm, "speak", NULL, 0, NULL, &error));
	g_assert_cmpstr(out->str, ==, "out:hello\nerr:oops\n");
	/* run and eval go through the same hook and host functions */
	g_string_truncate(out, 0);
	g_assert_true(tallow_suet_run_source(vm, "r.tlw",
		"import szzl;\nfn main() {\n\tprint(\"${add(1, 2)}\");\n\tnote(\"n\");\n}\n", NULL, &status, &error));
	g_assert_cmpstr(out->str, ==, "out:3\n");
	g_string_truncate(out, 0);
	g_assert_true(tallow_suet_eval(vm, "import szzl", &error));
	g_assert_true(tallow_suet_eval(vm, "shout(\"repl\")", &error));
	g_assert_cmpstr(out->str, ==, "out:REPL\n");
	g_assert_true(tallow_suet_call(vm, "noted", NULL, 0, NULL, &error));
	g_assert_cmpint(notes, ==, 2);
	/* the binding's data is released with the host */
	g_object_unref(vm);
	g_assert_cmpint(notes, ==, 102);
}

int
main(
	int     argc,
	char  **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/suet/host/load", test_load);
	g_test_add_func("/suet/host/scalars", test_host_scalars);
	g_test_add_func("/suet/host/structured", test_host_structured);
	g_test_add_func("/suet/host/errors", test_host_errors);
	g_test_add_func("/suet/host/call-args", test_call_args);
	g_test_add_func("/suet/host/state", test_state);
	g_test_add_func("/suet/host/signature", test_signature);
	g_test_add_func("/suet/host/value-parts", test_value_parts);
	g_test_add_func("/suet/host/value-ownership", test_value_ownership);
	g_test_add_func("/suet/host/limits", test_limits);
	g_test_add_func("/suet/host/sandbox", test_sandbox);
	g_test_add_func("/suet/host/uses-unbound", test_uses_and_unbound);
	g_test_add_func("/suet/host/reentrancy", test_reentrancy);
	g_test_add_func("/suet/host/unload-inside", test_unload_inside);
	g_test_add_func("/suet/host/output", test_output_and_destroy);
	return g_test_run();
}
