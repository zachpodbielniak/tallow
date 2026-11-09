/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * test-runtime.c - libtallow-rt: strings, the Buf builder, collections,
 * optionals, files and error reporting. Panicking helpers are checked in
 * subprocesses.
 */

#include "tallow-rt.h"
#include "tlw-test.h"

#include <string.h>

static void
test_str_basics(
	void
){
	g_autofree gchar *a = NULL;
	g_autofree gchar *b = NULL;
	g_autofree gchar *c = NULL;
	TlwOptI64 o;

	g_assert_cmpint(tlw_str_len("héllo"), ==, 6);
	g_assert_cmpint(tlw_str_at("abc", 1), ==, 'b');
	a = tlw_str_slice("abcdef", 1, 4);
	g_assert_cmpstr(a, ==, "bcd");
	/* out-of-range and inverted slices clamp instead of reading past the end */
	b = tlw_str_slice("abc", -5, 99);
	g_assert_cmpstr(b, ==, "abc");
	c = tlw_str_slice("abc", 2, 1);
	g_assert_cmpstr(c, ==, "");
	g_assert_true(tlw_str_eq("x", "x"));
	g_assert_true(tlw_str_eq(NULL, NULL));
	g_assert_false(tlw_str_eq("x", NULL));
	g_assert_cmpint(tlw_str_cmp("a", "b"), <, 0);
	o = tlw_str_find("hello", "ll");
	g_assert_true(o.has);
	g_assert_cmpint(o.val, ==, 2);
	o = tlw_str_find("hello", "z");
	g_assert_false(o.has);
	o = tlw_str_rfind("a.b.c", ".");
	g_assert_cmpint(o.val, ==, 3);
	o = tlw_str_find_byte("abc", 'c');
	g_assert_cmpint(o.val, ==, 2);
	g_assert_false(tlw_str_find_byte("abc", 0).has);
	g_assert_true(tlw_str_starts_with("tallow", "tal"));
	g_assert_true(tlw_str_ends_with("tallow", "low"));
	g_assert_true(tlw_str_contains("tallow", "all"));
}

static void
test_str_transform(
	void
){
	g_autofree gchar *t = tlw_str_trim("  x y \n");
	g_autofree gchar *u = tlw_str_upper("ab");
	g_autofree gchar *l = tlw_str_lower("AB");
	g_autofree gchar *r = tlw_str_replace("a-b-c", "-", "+");
	g_autofree gchar *r0 = tlw_str_replace("abc", "", "x");
	g_autofree gchar *rp = tlw_str_repeat("ab", 3);
	g_autofree gchar *sp = tlw_str_strip_prefix("prefix-x", "prefix-");
	g_autofree gchar *ss = tlw_str_strip_suffix("x.org", ".org");
	g_autofree gchar *ss2 = tlw_str_strip_suffix("x.org", ".tlw");
	g_autofree gchar *bn = tlw_str_basename("/a/b/c.tlw");
	g_autofree gchar *dn = tlw_str_dirname("/a/b/c.tlw");
	g_autofree gchar *pj = tlw_str_path_join("a", "b");
	g_autofree gchar *fb = tlw_str_from_byte('Z');
	g_autofree gchar *fi = tlw_str_from_i64(-42);

	g_assert_cmpstr(t, ==, "x y");
	g_assert_cmpstr(u, ==, "AB");
	g_assert_cmpstr(l, ==, "ab");
	g_assert_cmpstr(r, ==, "a+b+c");
	g_assert_cmpstr(r0, ==, "abc");
	g_assert_cmpstr(rp, ==, "ababab");
	g_assert_cmpstr(sp, ==, "x");
	g_assert_cmpstr(ss, ==, "x");
	g_assert_cmpstr(ss2, ==, "x.org");
	g_assert_cmpstr(bn, ==, "c.tlw");
	g_assert_cmpstr(dn, ==, "/a/b");
	g_assert_cmpstr(pj, ==, "a/b");
	g_assert_cmpstr(fb, ==, "Z");
	g_assert_cmpstr(fi, ==, "-42");
}

static void
test_str_parse_escape(
	void
){
	g_autofree gchar *e = NULL;
	g_autofree gchar *d = NULL;
	g_autofree gchar *d2 = NULL;

	g_assert_true(tlw_str_parse_i64("-17").has);
	g_assert_cmpint(tlw_str_parse_i64("-17").val, ==, -17);
	g_assert_false(tlw_str_parse_i64("12x").has);
	g_assert_false(tlw_str_parse_i64("").has);
	g_assert_false(tlw_str_parse_i64("99999999999999999999").has);
	g_assert_cmpfloat(tlw_str_parse_f64("2.5").val, ==, 2.5);
	g_assert_false(tlw_str_parse_f64("x").has);
	/* C escaping: quotes, backslashes, controls, and no trigraphs */
	e = tlw_str_c_escape("a\"b\\c\n\t\001?" "?=é");
	g_assert_cmpstr(e, ==, "a\\\"b\\\\c\\n\\t\\001?\\?=é");
	/* heredoc dedent keeps relative indentation, drops the margin */
	d = tlw_str_dedent("\n\t\tone\n\t\t\ttwo\n\t\t");
	g_assert_cmpstr(d, ==, "one\n\ttwo\n");
	d2 = tlw_str_dedent("\n  a\n\n  b\n  ");
	g_assert_cmpstr(d2, ==, "a\n\nb\n");
}

static void
test_str_split_join(
	void
){
	g_autoptr(GPtrArray) parts = tlw_str_split("a,b,,c", ",");
	g_autoptr(GPtrArray) bytes = tlw_str_split("xyz", "");
	g_autoptr(GPtrArray) lines = tlw_str_lines("one\ntwo\n");
	g_autoptr(GPtrArray) lines2 = tlw_str_lines("");
	g_autofree gchar *joined = NULL;

	/* regression: slicing an empty byte array gives "", not NULL */
	{
		g_autoptr(GArray) empty = tlw_str_bytes("");
		g_autofree gchar *es = tlw_bytes_slice(empty, 0, 0);

		g_assert_cmpstr(es, ==, "");
	}
	g_assert_cmpuint(parts->len, ==, 4);
	g_assert_cmpstr(g_ptr_array_index(parts, 2), ==, "");
	g_assert_cmpuint(bytes->len, ==, 3);
	g_assert_cmpuint(lines->len, ==, 2);
	g_assert_cmpuint(lines2->len, ==, 0);
	tlw_str_array_sort(parts);
	joined = tlw_str_join(parts, "|");
	g_assert_cmpstr(joined, ==, "|a|b|c");
}

static void
test_buf(
	void
){
	GString *b;
	g_autofree gchar *taken = NULL;

	b = tlw_buf_new();
	tlw_buf_push(b, "x=");
	tlw_buf_push_i64(b, -3);
	tlw_buf_push_byte(b, ';');
	tlw_buf_push_indent(b, 2);
	g_assert_cmpstr(tlw_buf_str(b), ==, "x=-3;\t\t");
	g_assert_cmpint(tlw_buf_len(b), ==, 7);
	tlw_buf_truncate(b, 4);
	taken = tlw_buf_take(b);
	g_assert_cmpstr(taken, ==, "x=-3");
	g_assert_cmpint(tlw_buf_len(b), ==, 0);
	tlw_buf_clear(b);
	tlw_buf_free(b);
	tlw_buf_free(NULL);
}

static void
test_collections(
	void
){
	g_autoptr(GPtrArray) a = g_ptr_array_new_with_free_func(g_free);
	g_autoptr(GHashTable) m = tlw_str_map_new(g_free);
	g_autoptr(GHashTable) mi = tlw_i64_map_new(NULL);
	g_autoptr(GPtrArray) keys = NULL;
	g_autoptr(GArray) ikeys = NULL;
	gchar *popped;
	gint64 k;

	g_ptr_array_add(a, g_strdup("a"));
	g_ptr_array_add(a, g_strdup("b"));
	tlw_ptr_array_set(a, 0, g_strdup("A"));
	g_assert_cmpstr(g_ptr_array_index(a, 0), ==, "A");
	tlw_ptr_array_insert(a, 1, g_strdup("mid"));
	g_assert_cmpstr(tlw_ptr_array_last(a), ==, "b");
	popped = tlw_ptr_array_pop(a);
	g_assert_cmpstr(popped, ==, "b");
	g_free(popped);
	tlw_ptr_array_remove(a, 0);
	g_assert_cmpuint(a->len, ==, 1);
	g_assert_cmpstr(g_ptr_array_index(a, 0), ==, "mid");

	g_hash_table_replace(m, g_strdup("z"), g_strdup("1"));
	g_hash_table_replace(m, g_strdup("a"), g_strdup("2"));
	keys = tlw_map_keys_sorted(m);
	g_assert_cmpstr(g_ptr_array_index(keys, 0), ==, "a");
	g_assert_cmpstr(g_ptr_array_index(keys, 1), ==, "z");

	g_hash_table_replace(mi, tlw_box_i64(9), NULL);
	g_hash_table_replace(mi, tlw_box_i64(-1), NULL);
	k = 9;
	g_assert_true(g_hash_table_contains(mi, &k));
	ikeys = tlw_map_i64_keys_sorted(mi);
	g_assert_cmpint(g_array_index(ikeys, gint64, 0), ==, -1);
	g_assert_cmpuint(tlw_index(2, 3), ==, 2);
}

static void
test_core(
	void
){
	gchar *argv[] = { (gchar *)"prog", (gchar *)"x", NULL };
	g_autoptr(GPtrArray) args = tlw_args_new(2, argv);
	gint argc;
	gchar **back;
	TlwOptBool ob;
	gpointer bi;

	g_assert_cmpuint(args->len, ==, 2);
	back = tlw_args_argv(args, &argc);
	g_assert_cmpint(argc, ==, 2);
	g_assert_cmpstr(back[1], ==, "x");
	g_assert_null(back[2]);
	g_assert_cmpstr(tlw_bool_str(TRUE), ==, "true");
	ob = tlw_opt_bool_some(FALSE);
	g_assert_true(ob.has);
	g_assert_false(tlw_opt_u8_none().has);
	bi = tlw_box_bool(TRUE);
	g_assert_true(*(gboolean *)bi);
	g_free(bi);
	bi = tlw_box_f64(1.5);
	g_assert_cmpfloat(*(gdouble *)bi, ==, 1.5);
	g_free(bi);
	g_assert_true(tlw_unwrap("x") != NULL);
	g_assert_true(g_error_matches(NULL, TLW_ERROR, 0) == FALSE);
}

static void
test_io(
	void
){
	g_autofree gchar *dir = tlw_test_tmpdir("runtime-io");
	g_autofree gchar *nested = g_build_filename(dir, "a", "b", NULL);
	g_autofree gchar *file = g_build_filename(nested, "f.txt", NULL);
	g_autofree gchar *back = NULL;
	g_autoptr(GError) error = NULL;

	g_assert_true(tlw_mkdir_p(nested, &error));
	g_assert_true(tlw_dir_exists(nested));
	g_assert_true(tlw_file_write(file, "tallow\n", &error));
	g_assert_true(tlw_file_exists(file));
	back = tlw_file_read(file, &error);
	g_assert_cmpstr(back, ==, "tallow\n");
	g_assert_null(tlw_file_read("/nonexistent/x", &error));
	g_assert_nonnull(error);
	g_assert_null(tlw_getenv("TLW_SURELY_UNSET_VARIABLE"));
}

/* panicking helpers abort; run them in subprocesses */
static void
test_panics(
	void
){
	if (g_test_subprocess()) {
		const gchar *which;

		which = g_getenv("TLW_PANIC_CASE");
		if (g_strcmp0(which, "index") == 0)
			tlw_index(3, 3);
		else if (g_strcmp0(which, "neg") == 0)
			tlw_index(-1, 3);
		else if (g_strcmp0(which, "unwrap") == 0)
			tlw_unwrap(NULL);
		else if (g_strcmp0(which, "pop") == 0)
			tlw_array_pop_check(0);
		else
			tlw_unreachable();
		return;
	}
	{
		static const gchar *const cases[] = { "index", "neg", "unwrap", "pop", "unreachable" };
		gsize i;

		for (i = 0; i < G_N_ELEMENTS(cases); i++) {
			g_setenv("TLW_PANIC_CASE", cases[i], TRUE);
			g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_INHERIT_STDIN);
			g_test_trap_assert_failed();
			g_test_trap_assert_stderr("*tallow: panic:*");
		}
	}
}

static void
test_report_error(
	void
){
	if (g_test_subprocess()) {
		g_autoptr(GError) e = g_error_new_literal(TLW_ERROR, TLW_ERROR_FAILED, "it broke");

		tlw_report_error("/usr/bin/demo", e);
		return;
	}
	g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_passed();
	g_test_trap_assert_stderr("demo: error: it broke\n");
}

/* a closure environment that counts how often it was freed */
static gint closure_frees = 0;

static void
count_free(
	gpointer    data
){
	closure_frees++;
	g_free(data);
}

static gint64
add_env(
	gpointer    env,
	gint64      x
){
	return *(gint64 *)env + x;
}

typedef gint64 (*AddFn)(gpointer env, gint64 x);

static void
test_closure(
	void
){
	TlwClosure *c;
	TlwClosure *c2;
	gint64 *env;

	env = g_new(gint64, 1);
	*env = 40;
	closure_frees = 0;
	c = tlw_closure_new((GCallback)add_env, env, count_free);
	g_assert_cmpint(((AddFn)c->fn)(c->env, 2), ==, 42);
	c2 = tlw_closure_ref(c);
	tlw_closure_unref(c);
	g_assert_cmpint(closure_frees, ==, 0);
	tlw_closure_unref(c2);
	g_assert_cmpint(closure_frees, ==, 1);
	/* no environment: nothing to free */
	c = tlw_closure_new((GCallback)add_env, NULL, NULL);
	tlw_closure_unref(c);
	tlw_closure_unref(NULL);
	g_assert_true(G_TYPE_IS_BOXED(tlw_closure_get_type()));
}

int
main(
	int     argc,
	char  **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/runtime/str/basics", test_str_basics);
	g_test_add_func("/runtime/str/transform", test_str_transform);
	g_test_add_func("/runtime/str/parse-escape", test_str_parse_escape);
	g_test_add_func("/runtime/str/split-join", test_str_split_join);
	g_test_add_func("/runtime/buf", test_buf);
	g_test_add_func("/runtime/collections", test_collections);
	g_test_add_func("/runtime/core", test_core);
	g_test_add_func("/runtime/io", test_io);
	g_test_add_func("/runtime/panics", test_panics);
	g_test_add_func("/runtime/report-error", test_report_error);
	g_test_add_func("/runtime/closure", test_closure);
	return g_test_run();
}
