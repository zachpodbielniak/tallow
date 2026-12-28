/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * test-runtime.c - libtallow-rt: strings, the Buf builder, collections,
 * optionals, files and error reporting. Panicking helpers are checked in
 * subprocesses.
 */

#include "tallow-rt.h"
#include "tlw-test.h"

#include <string.h>
#include <setjmp.h>
#include <glib/gstdio.h>
#include <unistd.h>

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
	g_assert_cmpint(tlw_str_at("abc", 0), ==, 'a');
	g_assert_cmpint(tlw_str_at("abc", 2), ==, 'c');
	g_assert_cmpint(tlw_str_at("h\xc3\xa9", 2), ==, 0xa9);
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
	g_autofree gchar *raw = NULL;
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
	/* bytes that are no UTF-8: alone, cut short, before a digit, at the end */
	raw = tlw_str_c_escape("\xff" "1\xc3\xa9\xe2\x82x\xf0\x9f\x98\x80\xc3");
	g_assert_cmpstr(raw, ==, "\\3771\xc3\xa9\\342\\202x\xf0\x9f\x98\x80\\303");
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

/* C arrays from GIR calls: copied into GArray / GPtrArray, and back */
static void
test_carrays(
	void
){
	g_autoptr(GArray) bytes = NULL;
	g_autoptr(GArray) empty = NULL;
	g_autoptr(GPtrArray) copied = NULL;
	g_autoptr(GPtrArray) counted = NULL;
	g_autoptr(GPtrArray) stolen = NULL;
	g_autoptr(GPtrArray) none = NULL;
	g_autoptr(GPtrArray) src = NULL;
	g_autofree gchar **view = NULL;
	g_autofree gchar **empty_view = NULL;
	gchar *borrowed[] = { (gchar *)"a", (gchar *)"b", (gchar *)"c", NULL };
	guint8 raw[] = { 1, 2, 3 };
	gchar **owned_v;
	guint8 *owned_bytes;

	/* scalars: a copy, a NULL array, and a transfer-full array freed after */
	bytes = tlw_carray_to_garray(raw, 3, sizeof(guint8), FALSE);
	g_assert_cmpuint(bytes->len, ==, 3);
	g_assert_cmpuint(g_array_index(bytes, guint8, 2), ==, 3);
	empty = tlw_carray_to_garray(NULL, 0, sizeof(gint64), FALSE);
	g_assert_cmpuint(empty->len, ==, 0);
	g_array_unref(g_steal_pointer(&bytes));
	owned_bytes = (guint8 *)g_memdup2(raw, sizeof(raw));
	bytes = tlw_carray_to_garray(owned_bytes, 2, sizeof(guint8), TRUE);
	g_assert_cmpuint(bytes->len, ==, 2);

	/* strings: NULL-terminated or counted, copied or taken over */
	copied = tlw_strv_to_array(borrowed, -1, FALSE);
	g_assert_cmpuint(copied->len, ==, 3);
	g_assert_cmpstr(g_ptr_array_index(copied, 1), ==, "b");
	g_assert_true(g_ptr_array_index(copied, 1) != (gpointer)borrowed[1]);
	counted = tlw_strv_to_array(borrowed, 2, FALSE);
	g_assert_cmpuint(counted->len, ==, 2);
	owned_v = g_strsplit("x,y", ",", -1);
	stolen = tlw_strv_to_array(owned_v, -1, TRUE);
	g_assert_cmpuint(stolen->len, ==, 2);
	g_assert_cmpstr(g_ptr_array_index(stolen, 0), ==, "x");
	none = tlw_strv_to_array(NULL, -1, TRUE);
	g_assert_cmpuint(none->len, ==, 0);

	/* a NULL-terminated view of a [str] shares its strings */
	src = tlw_strv_to_array(borrowed, -1, FALSE);
	view = tlw_strv_borrow(src);
	g_assert_cmpuint(g_strv_length(view), ==, 3);
	g_assert_true(view[0] == g_ptr_array_index(src, 0));
	g_assert_null(view[3]);
	empty_view = tlw_strv_borrow(NULL);
	g_assert_null(empty_view[0]);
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
		else if (g_strcmp0(which, "str_end") == 0)
			tlw_str_at("abc", 3);
		else if (g_strcmp0(which, "str_far") == 0)
			tlw_str_at("abc", G_MAXINT64);
		else if (g_strcmp0(which, "str_neg") == 0)
			tlw_str_at("abc", -1);
		else if (g_strcmp0(which, "unwrap") == 0)
			tlw_unwrap(NULL);
		else if (g_strcmp0(which, "pop") == 0)
			tlw_array_pop_check(0);
		else
			tlw_unreachable();
		return;
	}
	{
		static const gchar *const cases[] = { "index", "neg", "str_end", "str_far", "str_neg", "unwrap", "pop", "unreachable" };
		gsize i;

		for (i = 0; i < G_N_ELEMENTS(cases); i++) {
			g_setenv("TLW_PANIC_CASE", cases[i], TRUE);
			g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_INHERIT_STDIN);
			g_test_trap_assert_failed();
			g_test_trap_assert_stderr("*tallow: panic:*");
			/* a string index past the end still names the full length */
			if (g_str_has_prefix(cases[i], "str_"))
				g_test_trap_assert_stderr("*(length 3)*");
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

/* reload fingerprints: a marked type is adopted only under its own layout */
static void
test_reload_types(
	void
){
	GType t;

	g_assert_true(tlw_reload_type_compatible("TlwReloadTestType", "object a:gint64"));
	g_assert_cmpuint(tlw_reload_adopt_type("TlwReloadTestType", "object a:gint64"), ==, 0);
	t = g_type_register_static_simple(G_TYPE_OBJECT, "TlwReloadTestType", sizeof(GObjectClass), NULL,
		sizeof(GObject), NULL, (GTypeFlags)0);
	/* registered, but not by a reloadable program: nothing to adopt */
	g_assert_cmpuint(tlw_reload_adopt_type("TlwReloadTestType", "object a:gint64"), ==, 0);
	g_assert_false(tlw_reload_type_compatible("TlwReloadTestType", "object a:gint64"));
	g_assert_null(tlw_reload_type_layout("TlwReloadTestType"));
	tlw_reload_mark_type(t, "object a:gint64");
	g_assert_cmpuint(tlw_reload_adopt_type("TlwReloadTestType", "object a:gint64"), ==, t);
	g_assert_true(tlw_reload_type_compatible("TlwReloadTestType", "object a:gint64"));
	g_assert_cmpstr(tlw_reload_type_layout("TlwReloadTestType"), ==, "object a:gint64");
	/* a changed layout is neither adopted nor compatible */
	g_assert_cmpuint(tlw_reload_adopt_type("TlwReloadTestType", "object a:gint64 b:gint64"), ==, 0);
	g_assert_false(tlw_reload_type_compatible("TlwReloadTestType", "object a:gint64 b:gint64"));
	g_assert_null(tlw_reload_type_layout("NoSuchType"));
}

/* $(...) without a shell: output, status, pipelines, redirections, proc */
static void
test_sh(
	void
){
	TlwCmd *cmd;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *out = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *contents = NULL;
	g_autoptr(TlwProc) proc = NULL;

	/* a command never run is freed (leak-checked under SANITIZE=1) */
	cmd = tlw_cmd_new();
	tlw_cmd_word(cmd, "true");
	tlw_cmd_free(cmd);
	tlw_cmd_free(NULL);

	/* words are arguments: a space stays inside one */
	cmd = tlw_cmd_new();
	tlw_cmd_word(cmd, "printf");
	tlw_cmd_word(cmd, "%s|");
	tlw_cmd_word(cmd, "a b");
	tlw_cmd_word(cmd, "c");
	out = tlw_cmd_output(cmd, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(out, ==, "a b|c|");
	g_clear_pointer(&out, g_free);

	/* a pipeline, trailing newlines trimmed */
	cmd = tlw_cmd_new();
	tlw_cmd_word(cmd, "printf");
	tlw_cmd_word(cmd, "b\na\n");
	tlw_cmd_pipe(cmd);
	tlw_cmd_word(cmd, "sort");
	out = tlw_cmd_output(cmd, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(out, ==, "a\nb");
	g_clear_pointer(&out, g_free);

	/* failure: status and stderr in the error; pipefail */
	cmd = tlw_cmd_new();
	tlw_cmd_word(cmd, "sh");
	tlw_cmd_word(cmd, "-c");
	tlw_cmd_word(cmd, "echo oops >&2; exit 3");
	tlw_cmd_pipe(cmd);
	tlw_cmd_word(cmd, "cat");
	out = tlw_cmd_output(cmd, &error);
	g_assert_null(out);
	g_assert_error(error, TLW_ERROR, TLW_ERROR_COMMAND);
	g_assert_nonnull(strstr(error->message, "status 3"));
	g_assert_nonnull(strstr(error->message, "oops"));
	g_clear_error(&error);

	/* an empty stdout is "", not NULL */
	cmd = tlw_cmd_new();
	tlw_cmd_word(cmd, "true");
	out = tlw_cmd_output(cmd, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(out, ==, "");
	g_clear_pointer(&out, g_free);

	/* status position */
	cmd = tlw_cmd_new();
	tlw_cmd_word(cmd, "true");
	g_assert_true(tlw_cmd_status(cmd));
	cmd = tlw_cmd_new();
	tlw_cmd_word(cmd, "false");
	g_assert_false(tlw_cmd_status(cmd));
	cmd = tlw_cmd_new();
	tlw_cmd_word(cmd, "tlw-no-such-command");
	g_assert_false(tlw_cmd_check(cmd, &error));
	g_assert_error(error, TLW_ERROR, TLW_ERROR_COMMAND);
	g_clear_error(&error);

	/* redirections */
	dir = g_dir_make_tmp("tlw-sh-XXXXXX", NULL);
	file = g_build_filename(dir, "out.txt", NULL);
	cmd = tlw_cmd_new();
	tlw_cmd_word(cmd, "echo");
	tlw_cmd_word(cmd, "one");
	tlw_cmd_redirect(cmd, ">", file);
	g_assert_true(tlw_cmd_check(cmd, &error));
	cmd = tlw_cmd_new();
	tlw_cmd_word(cmd, "echo");
	tlw_cmd_word(cmd, "two");
	tlw_cmd_redirect(cmd, ">>", file);
	g_assert_true(tlw_cmd_check(cmd, &error));
	g_assert_true(g_file_get_contents(file, &contents, NULL, NULL));
	g_assert_cmpstr(contents, ==, "one\ntwo\n");
	cmd = tlw_cmd_new();
	tlw_cmd_word(cmd, "wc");
	tlw_cmd_word(cmd, "-l");
	tlw_cmd_redirect(cmd, "<", file);
	out = tlw_cmd_output(cmd, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(g_strstrip(out), ==, "2");
	g_unlink(file);
	g_rmdir(dir);

	/* proc: everything captured, never an error */
	cmd = tlw_cmd_new();
	tlw_cmd_word(cmd, "sh");
	tlw_cmd_word(cmd, "-c");
	tlw_cmd_word(cmd, "echo out; echo err >&2; exit 4");
	proc = tlw_cmd_run(cmd);
	g_assert_cmpint(tlw_proc_status(proc), ==, 4);
	g_assert_cmpstr(tlw_proc_stdout(proc), ==, "out\n");
	g_assert_cmpstr(tlw_proc_stderr(proc), ==, "err\n");
}

/* glob patterns and the directory walk */
static void
test_glob(
	void
){
	g_autofree gchar *dir = NULL;
	g_autofree gchar *pat = NULL;
	g_autofree gchar *pat2 = NULL;
	g_autoptr(GPtrArray) hits = NULL;
	g_autoptr(GPtrArray) hits2 = NULL;
	const gchar *files[] = { "a.org", "b.txt", "sub/c.org", "sub/deep/d.org", ".hidden.org", NULL };
	guint i;

	g_assert_true(tlw_glob_match("*.org", "x.org"));
	g_assert_false(tlw_glob_match("*.org", "x.txt"));
	g_assert_true(tlw_glob_match("?.c", "a.c"));
	g_assert_true(tlw_glob_match("[a-c]x", "bx"));
	g_assert_false(tlw_glob_match("[!a-c]x", "bx"));
	g_assert_true(tlw_glob_match("@(foo|bar).txt", "bar.txt"));
	g_assert_false(tlw_glob_match("@(foo|bar).txt", "baz.txt"));
	g_assert_true(tlw_glob_match("!(foo).txt", "baz.txt"));
	g_assert_false(tlw_glob_match("!(foo).txt", "foo.txt"));

	dir = g_dir_make_tmp("tlw-glob-XXXXXX", NULL);
	for (i = 0; files[i] != NULL; i++) {
		g_autofree gchar *path = g_build_filename(dir, files[i], NULL);
		g_autofree gchar *parent = g_path_get_dirname(path);

		g_mkdir_with_parents(parent, 0700);
		g_file_set_contents(path, "x", -1, NULL);
	}
	pat = g_strdup_printf("%s/**/*.org", dir);
	hits = tlw_glob(pat);
	g_assert_cmpuint(hits->len, ==, 3);
	g_assert_true(g_str_has_suffix(g_ptr_array_index(hits, 0), "/a.org"));
	g_assert_true(g_str_has_suffix(g_ptr_array_index(hits, 2), "/sub/deep/d.org"));
	pat2 = g_strdup_printf("%s/*.@(txt|md)", dir);
	hits2 = tlw_glob(pat2);
	g_assert_cmpuint(hits2->len, ==, 1);
	for (i = 0; files[i] != NULL; i++) {
		g_autofree gchar *path = g_build_filename(dir, files[i], NULL);

		g_unlink(path);
	}
	{
		g_autofree gchar *deep = g_build_filename(dir, "sub", "deep", NULL);
		g_autofree gchar *sub = g_build_filename(dir, "sub", NULL);

		g_rmdir(deep);
		g_rmdir(sub);
		g_rmdir(dir);
	}
}

/* the jump the contract handler below leaves through */
static sigjmp_buf contract_jump;
static gchar *contract_seen = NULL;

static void
on_contract(
	const gchar    *kind,
	const gchar    *where,
	const gchar    *text,
	gpointer        user_data
){
	g_free(contract_seen);
	contract_seen = g_strdup_printf("%s|%s|%s|%s", kind, where, text, (const gchar *)user_data);
	siglongjmp(contract_jump, 1);
}

static void
test_contract_handler(
	void
){
	gpointer data;
	volatile gint reached;

	/* the default is no handler */
	g_assert_null(tlw_contract_get_handler(NULL));
	tlw_contract_set_handler(on_contract, (gpointer)"host");
	g_assert_true(tlw_contract_get_handler(&data) == on_contract);
	g_assert_cmpstr((const gchar *)data, ==, "host");

	/* a violation reaches the handler, which leaves by longjmp */
	reached = 0;
	if (sigsetjmp(contract_jump, 0) == 0) {
		tlw_contract_failed("requires", "k.tlw:3", "n > 0");
		reached = 1;
	}
	g_assert_cmpint(reached, ==, 0);
	g_assert_cmpstr(contract_seen, ==, "requires|k.tlw:3|n > 0|host");
	/* the handler is cleared while it runs, so a host reinstalls it */
	g_assert_null(tlw_contract_get_handler(NULL));
	g_clear_pointer(&contract_seen, g_free);

	/* with none set again, a violation aborts (in a subprocess) */
	if (g_test_subprocess()) {
		tlw_contract_failed("ensures", "k.tlw:9", "result >= 0");
		return;
	}
	g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_failed();
	g_test_trap_assert_stderr("*contract violated: ensures result >= 0 (k.tlw:9)*");
}

static void
on_panic(
	const gchar    *message,
	gpointer        user_data
){
	g_free(contract_seen);
	contract_seen = g_strdup_printf("%s|%s", message, (const gchar *)user_data);
	siglongjmp(contract_jump, 1);
}

/* a panic reaches the thread's handler, which leaves by longjmp */
static void
test_panic_handler(
	void
){
	gpointer data;
	volatile gint reached;

	g_assert_null(tlw_panic_get_handler(NULL));
	tlw_panic_set_handler(on_panic, (gpointer)"host");
	g_assert_true(tlw_panic_get_handler(&data) == on_panic);
	g_assert_cmpstr((const gchar *)data, ==, "host");
	reached = 0;
	if (sigsetjmp(contract_jump, 0) == 0) {
		(void)tlw_div_floor_i64(1, 0);
		reached = 1;
	}
	g_assert_cmpint(reached, ==, 0);
	g_assert_cmpstr(contract_seen, ==, "division by zero|host");
	/* cleared while it runs, so a panic in it aborts */
	g_assert_null(tlw_panic_get_handler(NULL));
	g_clear_pointer(&contract_seen, g_free);
	tlw_panic_set_handler(NULL, (gpointer)"unused");
	g_assert_null(tlw_panic_get_handler(&data));
	g_assert_null(data);
}

/* text that ends inside a UTF-8 sequence (a slice of bytes) maps ASCII only;
 * the buffers are exact, so a read past the terminator is a sanitizer error */
static void
test_str_case_of_bytes(
	void
){
	g_autofree gchar *cut = g_strdup("ab\xf0");
	g_autofree gchar *up = tlw_str_upper(cut);
	g_autofree gchar *down = tlw_str_lower(up);
	g_autofree gchar *text = tlw_str_upper("h\xc3\xa9");

	g_assert_cmpstr(up, ==, "AB\xf0");
	g_assert_cmpstr(down, ==, "ab\xf0");
	g_assert_cmpstr(text, ==, "H\xc3\x89");
}

static void
test_mul_div(
	void
){
	TlwOptI64 o;

	/* the product overflows i64 but the quotient fits */
	o = tlw_mul_div_i64(G_MAXINT64, 3, 4);
	g_assert_true(o.has);
	g_assert_cmpint(o.val, ==, G_GINT64_CONSTANT(6917529027641081855));
	o = tlw_mul_mod_i64(G_MAXINT64, 3, 4);
	g_assert_true(o.has);
	g_assert_cmpint(o.val, ==, 1);
	/* truncation toward zero, remainder with the dividend's sign */
	o = tlw_mul_div_i64(-7, 3, 2);
	g_assert_cmpint(o.val, ==, -10);
	o = tlw_mul_mod_i64(-7, 3, 2);
	g_assert_cmpint(o.val, ==, -1);
	/* G_MININT64 * -1 / 1 does not fit */
	o = tlw_mul_div_i64(G_MININT64, -1, 1);
	g_assert_false(o.has);
	o = tlw_mul_div_i64(G_MININT64, -1, -1);
	g_assert_true(o.has);
	g_assert_cmpint(o.val, ==, G_MININT64);
	/* division by zero */
	g_assert_false(tlw_mul_div_i64(1, 1, 0).has);
	g_assert_false(tlw_mul_mod_i64(1, 1, 0).has);
}

/*
 * test_secret:
 *
 * the wipe behind `@secret` newtypes (0.40) clears every byte in place, and
 * the free functions and cleanup handlers take NULL.
 */
static void
test_secret(
	void
){
	gchar text[] = "hunter2";
	guint8 bytes[] = { 1, 2, 3, 0, 5 };
	GArray *a;
	guint i;

	tlw_secret_wipe(text);
	for (i = 0; i < sizeof(text); i++)
		g_assert_cmpint(text[i], ==, 0);
	a = g_array_new(FALSE, FALSE, sizeof(guint8));
	g_array_append_vals(a, bytes, G_N_ELEMENTS(bytes));
	tlw_secret_bytes_wipe(a);
	g_assert_cmpuint(a->len, ==, G_N_ELEMENTS(bytes));
	for (i = 0; i < a->len; i++)
		g_assert_cmpuint(g_array_index(a, guint8, i), ==, 0);
	{
		GArray *c = g_array_new(FALSE, FALSE, sizeof(guint8));
		guint8 one = 1;

		g_assert_false(tlw_constant_time_eq(a, c));
		g_assert_true(tlw_constant_time_eq(c, c));
		g_array_append_vals(c, a->data, a->len);
		g_assert_true(tlw_constant_time_eq(a, c));
		/* a difference anywhere counts */
		for (i = 0; i < c->len; i++) {
			g_array_index(c, guint8, i) ^= one;
			g_assert_false(tlw_constant_time_eq(a, c));
			g_array_index(c, guint8, i) ^= one;
		}
		g_array_unref(c);
	}
	tlw_secret_bytes_free(a);
	tlw_secret_bytes_free(NULL);
	tlw_secret_bytes_wipe(NULL);
	tlw_secret_wipe(NULL);
	tlw_secret_free(NULL);
	tlw_secret_free(g_strdup("gone"));
	{
		gchar *s __attribute__((cleanup(tlw_secret_cleanup))) = g_strdup("x");
		GArray *b __attribute__((cleanup(tlw_secret_bytes_cleanup))) = NULL;

		g_assert_cmpstr(s, ==, "x");
		g_assert_null(b);
	}
}

/*
 * test_expect:
 *
 * `x.expect("why")` (0.40) hands the pointer through, and on NULL aborts
 * with the reason in the message.
 */
static void
test_expect(
	void
){
	const gchar *s = "there";

	if (g_test_subprocess()) {
		tlw_expect(NULL, "checked \"above\", 100%");
		return;
	}
	g_assert_true(tlw_expect(s, "set above") == (gpointer)s);
	g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_failed();
	g_test_trap_assert_stderr("*panic: none, but expected: checked \"above\", 100%*");
}

/* set by main() when it was started as "... --print-self-exe" */
#define PRINT_SELF_EXE "--print-self-exe"

/* the file of this program, as a run of @path sees it */
static gchar *
self_exe_of(
	const gchar    *path
){
	const gchar *argv[] = { path, PRINT_SELF_EXE, NULL };
	g_autoptr(GError) error = NULL;
	gchar *out = NULL;
	gint status = 0;

	g_spawn_sync(NULL, (gchar **)argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, &out, NULL, &status, &error);
	g_assert_no_error(error);
	g_assert_cmpint(status, ==, 0);
	return out;
}

/* absolute, this very file, and the same through a symbolic link */
static void
test_self_exe(
	void
){
	g_autofree gchar *exe = tlw_self_exe();
	g_autofree gchar *base = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *link = NULL;
	g_autofree gchar *direct = NULL;
	g_autofree gchar *linked = NULL;
	g_autoptr(GError) error = NULL;

	g_assert_nonnull(exe);
	g_assert_true(g_path_is_absolute(exe));
	g_assert_true(g_file_test(exe, G_FILE_TEST_IS_EXECUTABLE));
	g_assert_false(g_file_test(exe, G_FILE_TEST_IS_SYMLINK));
	base = g_path_get_basename(exe);
	g_assert_cmpstr(base, ==, "test-runtime");
	direct = self_exe_of(exe);
	g_assert_cmpstr(direct, ==, exe);

	dir = g_dir_make_tmp("tlw-self-exe-XXXXXX", &error);
	g_assert_no_error(error);
	link = g_build_filename(dir, "another-name", NULL);
	g_assert_cmpint(symlink(exe, link), ==, 0);
	linked = self_exe_of(link);
	g_assert_cmpstr(linked, ==, exe);
	g_assert_cmpint(g_unlink(link), ==, 0);
	g_assert_cmpint(g_rmdir(dir), ==, 0);
}

int
main(
	int     argc,
	char  **argv
){
	if (argc == 2 && strcmp(argv[1], PRINT_SELF_EXE) == 0) {
		g_autofree gchar *exe = tlw_self_exe();

		g_print("%s", exe != NULL ? exe : "");
		return 0;
	}
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/runtime/str/basics", test_str_basics);
	g_test_add_func("/runtime/str/transform", test_str_transform);
	g_test_add_func("/runtime/str/parse-escape", test_str_parse_escape);
	g_test_add_func("/runtime/str/split-join", test_str_split_join);
	g_test_add_func("/runtime/buf", test_buf);
	g_test_add_func("/runtime/collections", test_collections);
	g_test_add_func("/runtime/carrays", test_carrays);
	g_test_add_func("/runtime/core", test_core);
	g_test_add_func("/runtime/io", test_io);
	g_test_add_func("/runtime/panics", test_panics);
	g_test_add_func("/runtime/report-error", test_report_error);
	g_test_add_func("/runtime/closure", test_closure);
	g_test_add_func("/runtime/reload-types", test_reload_types);
	g_test_add_func("/runtime/sh", test_sh);
	g_test_add_func("/runtime/glob", test_glob);
	g_test_add_func("/runtime/contract-handler", test_contract_handler);
	g_test_add_func("/runtime/panic-handler", test_panic_handler);
	g_test_add_func("/runtime/str/case-of-bytes", test_str_case_of_bytes);
	g_test_add_func("/runtime/mul-div", test_mul_div);
	g_test_add_func("/runtime/secret", test_secret);
	g_test_add_func("/runtime/expect", test_expect);
	g_test_add_func("/runtime/self-exe", test_self_exe);
	return g_test_run();
}
