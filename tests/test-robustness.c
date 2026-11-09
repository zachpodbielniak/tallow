/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * test-robustness.c - mutation testing of the tallow0 front end.
 *
 * Every corpus source is mutated many times (byte deletions, duplicated
 * ranges, inserted punctuation, swapped lines, truncation) and pushed
 * through load + check (+ emit when accepted). The compiler must never
 * crash, hang or accept garbage silently: each mutant either checks
 * cleanly or produces at least one diagnostic.
 *
 * Batches run in a subprocess with a timeout so a crash or hang is a
 * test failure that names the seed, not a dead suite. Reproduce with
 *   build/release/tests/test-robustness --seed=R02S...
 * and TLW_ROBUST_ITERS to run longer (default 40 mutants per file).
 */

#include "tlw0-check.h"
#include "tlw0-emit.h"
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
run_batch(
	const gchar    *corpus_file
){
	g_autofree gchar *src = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *std = NULL;
	gint iters;
	gint i;
	const gchar *env;

	src = tlw_test_read(corpus_file);
	g_assert_nonnull(src);
	dir = tlw_test_tmpdir("robust");
	path = g_build_filename(dir, "mutant.tlw", NULL);
	std = g_build_filename(TLW_TEST_SRCDIR, "std", NULL);
	env = g_getenv("TLW_ROBUST_ITERS");
	iters = env != NULL ? (gint)g_ascii_strtoll(env, NULL, 10) : 40;
	for (i = 0; i < iters; i++) {
		g_autofree gchar *m = mutate(src);
		Tlw0Arena *arena;
		Tlw0Diag diag;
		Tlw0Program *prog;
		gboolean ok;

		g_assert_true(g_file_set_contents_full(path, m, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0644, NULL));
		arena = tlw0_arena_new();
		tlw0_diag_init(&diag);
		prog = tlw0_program_new(arena, &diag);
		tlw0_program_add_search_dir(prog, std);
		ok = tlw0_program_load(prog, path, TRUE) && tlw0_program_check(prog);
		if (ok) {
			Tlw0EmitOptions opts;
			g_autofree gchar *c = NULL;

			opts.line_directives = TRUE;
			opts.out_name = "m.c";
			c = tlw0_emit_program(prog, &opts);
			g_assert_nonnull(c);
		} else if (diag.out->len == 0) {
			g_error("mutant %d of %s was rejected without a diagnostic:\n%s", i, corpus_file, m);
		}
		tlw0_program_free(prog);
		tlw0_diag_clear(&diag);
		tlw0_arena_free(arena);
	}
}

static void
test_file(
	gconstpointer   data
){
	const gchar *file;

	file = data;
	if (g_test_subprocess()) {
		run_batch(file);
		return;
	}
	g_test_trap_subprocess(NULL, 120 * G_USEC_PER_SEC, G_TEST_SUBPROCESS_INHERIT_STDERR);
	if (!g_test_trap_has_passed())
		g_test_message("mutation batch for %s crashed or hung; rerun with the seed above", file);
	g_test_trap_assert_passed();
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
