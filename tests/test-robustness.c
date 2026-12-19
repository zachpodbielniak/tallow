/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * test-robustness.c - mutation testing of the tallow front end.
 *
 * Every corpus source is mutated many times (byte deletions, duplicated
 * ranges, inserted punctuation, swapped bytes, truncation) and handed to
 * `tallow check` in a child process with a timeout. The compiler must
 * never crash, hang or reject silently: each mutant either checks cleanly
 * (exit 0) or produces at least one diagnostic (exit 1).
 *
 * A failure names the mutant and its source. Reproduce with
 *   build/release/tests/test-robustness --seed=R02S...
 * and TLW_ROBUST_ITERS to run longer (default 12 mutants per file).
 */

#include "tlw-test.h"

#include <string.h>

static gchar *
mutate(
	const gchar    *src
){
	GString *s;
	gint ops;
	gint k;
	static const gchar punct[] = "{}()[];,.:=>-|?!\"'$\\@_\n\tx0";

	s = g_string_new(src);
	ops = g_test_rand_int_range(1, 4);
	for (k = 0; k < ops && s->len > 0; k++) {
		gint op;
		gint a;
		gint b;

		op = g_test_rand_int_range(0, 6);
		a = g_test_rand_int_range(0, (gint)s->len);
		b = a + g_test_rand_int_range(1, 12);
		if (b > (gint)s->len)
			b = (gint)s->len;
		switch (op) {
		case 0:
			/* delete a short range */
			g_string_erase(s, a, b - a);
			break;
		case 1: {
			/* duplicate a range in place */
			g_autofree gchar *piece = g_strndup(s->str + a, (gsize)(b - a));

			g_string_insert(s, a, piece);
			break;
		}
		case 2:
			/* insert one punctuation character */
			g_string_insert_c(s, a, punct[g_test_rand_int_range(0, (gint)sizeof(punct) - 1)]);
			break;
		case 3:
			/* truncate */
			g_string_truncate(s, (gsize)a);
			break;
		case 4: {
			/* swap two bytes */
			gchar t;

			t = s->str[a];
			s->str[a] = s->str[b - 1];
			s->str[b - 1] = t;
			break;
		}
		default:
			/* overwrite a byte with random printable ASCII */
			s->str[a] = (gchar)g_test_rand_int_range(32, 127);
			break;
		}
	}
	return g_string_free_and_steal(s);
}

static void
test_file(
	gconstpointer   data
){
	g_autofree gchar *src = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *std = NULL;
	const gchar *corpus_file;
	const gchar *tallow;
	const gchar *env;
	gint iters;
	gint i;

	/* each mutant is written to one file and checked by a fresh tallow */
	corpus_file = data;
	tallow = g_getenv("TLW_TALLOW");
	if (tallow == NULL) {
		g_test_skip("TLW_TALLOW is not set");
		return;
	}
	src = tlw_test_read(corpus_file);
	g_assert_nonnull(src);
	dir = tlw_test_tmpdir("robust");
	path = g_build_filename(dir, "mutant.tlw", NULL);
	std = g_build_filename(TLW_TEST_SRCDIR, "std", NULL);
	env = g_getenv("TLW_ROBUST_ITERS");
	iters = env != NULL ? (gint)g_ascii_strtoll(env, NULL, 10) : 12;
	for (i = 0; i < iters; i++) {
		g_autofree gchar *m = mutate(src);
		const gchar *argv[6];
		TlwRun r;

		g_assert_true(g_file_set_contents_full(path, m, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0644, NULL));
		argv[0] = tallow;
		argv[1] = "check";
		argv[2] = "--std";
		argv[3] = std;
		argv[4] = path;
		argv[5] = NULL;
		tlw_test_run(argv, dir, NULL, 30, &r);

		/* 0 = accepted, 1 = diagnosed; anything else is a crash or a hang */
		if (r.status != 0 && r.status != 1)
			g_error("mutant %d of %s: tallow check exited %d\n%s\n--- source ---\n%s",
				i, corpus_file, r.status, r.err, m);
		if (r.status == 1 && (r.err == NULL || strstr(r.err, "error") == NULL))
			g_error("mutant %d of %s was rejected without a diagnostic:\n%s", i, corpus_file, m);
		tlw_run_clear(&r);
	}
}

/* a diagnostic quotes the source line as it is: a mutant that splits a
 * UTF-8 sequence makes stderr that is not UTF-8, which is still a
 * diagnostic, not a failed run */
static void
test_output_not_utf8(
	void
){
	static const gchar *const argv[] = {
		"sh", "-c", "printf 'x\\303,\\251' >&2; printf '\\377'", NULL
	};
	TlwRun r;

	tlw_test_run(argv, NULL, NULL, 30, &r);
	g_assert_cmpint(r.status, ==, 0);
	g_assert_cmpstr(r.err, ==, "x\303,\251");
	g_assert_cmpstr(r.out, ==, "\377");
	tlw_run_clear(&r);
}

int
main(
	int     argc,
	char  **argv
){
	static const gchar *const kinds[] = { "run", "lowering", "leaks", "errors" };
	g_autoptr(GPtrArray) files = NULL;
	gsize k;

	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/robustness/harness/output-not-utf8", test_output_not_utf8);
	files = g_ptr_array_new_with_free_func(g_free);
	for (k = 0; k < G_N_ELEMENTS(kinds); k++) {
		g_autofree gchar *dir = g_build_filename(TLW_TEST_SRCDIR, "tests", "corpus", kinds[k], NULL);
		g_autoptr(GDir) d = g_dir_open(dir, 0, NULL);
		const gchar *e;

		if (d == NULL)
			continue;
		while ((e = g_dir_read_name(d)) != NULL) {
			gchar *f;
			g_autofree gchar *tp = NULL;

			if (!g_str_has_suffix(e, ".tlw"))
				continue;
			f = g_build_filename(dir, e, NULL);
			g_ptr_array_add(files, f);
			tp = g_strdup_printf("/robustness/%s/%s", kinds[k], e);
			g_test_add_data_func(tp, f, test_file);
		}
	}
	return g_test_run();
}
