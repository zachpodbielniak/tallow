/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * test-corpus.c - end-to-end tests over tests/corpus/.
 *
 * Every case runs once per compiler under test (since 0.11.0 only the
 * self-hosted tallow; tallow0 ran the same corpus before it was retired):
 *
 *   run/NAME.tlw       render, gcc -Werror, run; compare NAME.out (stdout),
 *                      NAME.exit (status, default 0), NAME.stderr (optional);
 *                      NAME.args (one argument per line) and NAME.stdin feed it
 *   leaks/NAME.tlw     like run/; under SANITIZE=1 LeakSanitizer is armed, so
 *                      a leak or double free in generated code fails the case
 *   errors/NAME.tlw    must be rejected; stderr equals NAME.err (or the
 *                      per-compiler NAME.COMPILER.err when diagnostics differ)
 *   lowering/NAME.tlw  rendered C equals the golden NAME.COMPILER.c, compiles
 *                      with -Werror, and runs against NAME.out when present;
 *                      NAME.flags adds render options (one per line, e.g.
 *                      --reloadable), here and in run/ and leaks/
 *   explain/NAME.tlw   `tallow explain NAME.args... NAME.tlw` prints NAME.out
 *   fmt/NAME.tlw       `tallow fmt NAME.tlw` prints NAME.out
 *   verify/NAME.tlw    `tallow verify NAME.args... NAME.tlw` prints NAME.out
 *                      and exits with NAME.exit (default 0); skipped without
 *                      z3 or cvc5
 *   fuzz/NAME.tlw      `tallow fuzz NAME.args... NAME.tlw` (0.29) prints NAME.out
 *                      and exits with NAME.exit (default 0); NAME.args
 *                      fixes the seed, so the output is the same each run
 *   manifest/NAME.yaml `tallow manifest NAME.yaml` (0.20): the YAML reader and
 *                      the tallow.yaml schema; stdout equals NAME.out, or,
 *                      when NAME.err exists, it fails (status 1) with exactly
 *                      that stderr
 *   gir/NAME.tlw       uses GIR repositories: renders and compiles (NAME.pkgs
 *                      lists extra pkg-config packages); runs against NAME.out
 *                      when present
 *
 * A first-line comment `@needs gtk` skips a case unless TLW_TEST_GTK=1;
 * `@needs gmp` skips it unless the runtime has tallow.num (TLW_HAVE_GMP=1);
 * `@needs landlock` skips it on kernels without Landlock (the capability
 * sandbox cannot confine the program there).
 * `@needs tallow` is a leftover marker from the stage-0 days (the case used
 * features outside the tallow0 subset) and no longer changes anything.
 */

#include "tallow-rt.h"
#include "tlw-test.h"

#include <string.h>

typedef struct
{
	const TlwCompiler *compiler;
	gchar             *kind;   /* run, leaks, errors, lowering, gir, explain */
	gchar             *dir;    /* absolute corpus directory */
	gchar             *name;   /* case name without .tlw */
} Case;

static gchar *
side(
	const Case     *c,
	const gchar    *ext
){
	g_autofree gchar *f = g_strdup_printf("%s.%s", c->name, ext);

	return g_build_filename(c->dir, f, NULL);
}

static gboolean
needs(
	const gchar    *src,
	const gchar    *what
){
	g_autofree gchar *tag = g_strdup_printf("@needs %s", what);
	const gchar *nl;

	/* only the leading comment counts */
	nl = strstr(src, "*/");
	if (nl == NULL)
		return FALSE;
	return g_strstr_len(src, nl - src, tag) != NULL;
}

static void
run_binary(
	const Case     *c,
	const gchar    *exe
){
	g_autofree gchar *args_path = side(c, "args");
	g_autofree gchar *stdin_path = side(c, "stdin");
	g_autofree gchar *out_path = side(c, "out");
	g_autofree gchar *exit_path = side(c, "exit");
	g_autofree gchar *stderr_path = side(c, "stderr");
	g_autofree gchar *args_text = tlw_test_read(args_path);
	g_autofree gchar *stdin_text = tlw_test_read(stdin_path);
	g_autofree gchar *exit_text = tlw_test_read(exit_path);
	g_autoptr(GPtrArray) argv = g_ptr_array_new_with_free_func(g_free);
	gint want_status;
	TlwRun r;

	g_ptr_array_add(argv, g_strdup(exe));
	if (args_text != NULL) {
		g_auto(GStrv) lines = g_strsplit(args_text, "\n", -1);
		guint i;

		for (i = 0; lines[i] != NULL; i++)
			if (lines[i][0] != '\0')
				g_ptr_array_add(argv, g_strdup(lines[i]));
	}
	g_ptr_array_add(argv, NULL);
	tlw_test_run((const gchar * const *)argv->pdata, c->dir, stdin_text, 60, &r);
	want_status = exit_text != NULL ? (gint)g_ascii_strtoll(exit_text, NULL, 10) : 0;
	if (r.status != want_status) {
		g_test_message("%s: exit %d, expected %d\nstderr:\n%s", c->name, r.status, want_status, r.err);
		g_test_fail();
	}
	if (g_file_test(out_path, G_FILE_TEST_EXISTS) || g_strcmp0(g_getenv("TLW_UPDATE_GOLDEN"), "1") == 0)
		tlw_test_golden(out_path, r.out);
	if (g_file_test(stderr_path, G_FILE_TEST_EXISTS))
		tlw_test_golden(stderr_path, r.err);
	tlw_run_clear(&r);
}

/* run a shell command in `dir`, failing the test on a nonzero status */
static gboolean
shell_ok(
	const gchar    *dir,
	const gchar    *cmd,
	const gchar    *what
){
	const gchar *argv[4];
	TlwRun r;
	gboolean ok;

	argv[0] = "/bin/sh";
	argv[1] = "-c";
	argv[2] = cmd;
	argv[3] = NULL;
	tlw_test_run(argv, dir, NULL, 120, &r);
	ok = r.status == 0;
	if (!ok) {
		g_test_message("%s failed (%d):\n%s%s", what, r.status, r.out, r.err);
		g_test_fail();
	}
	tlw_run_clear(&r);
	return ok;
}

static void
test_library(
	const Case     *c,
	const gchar    *tlw,
	const gchar    *tmp,
	const gchar    *consumer
){
	g_autofree gchar *std = g_build_filename(TLW_TEST_SRCDIR, "std", NULL);
	g_autofree gchar *base = g_path_get_basename(c->name);
	g_autofree gchar *render = NULL;
	g_autofree gchar *gir = NULL;
	g_autofree gchar *build = NULL;

	/* the full header (-H) and the API alone (--public-header, 0.27); a
	 * consumer includes either */
	render = g_strdup_printf("'%s' render --std '%s' --no-line '%s' -o '%s.c' -H '%s.h' --public-header '%s.api.h' --gir Lib-1.0.gir",
		c->compiler->path, std, tlw, base, base, base);
	if (!shell_ok(tmp, render, "render -H --public-header --gir"))
		return;
	/* the header documents ownership for C callers (regression: -H once
	 * wrote bare prototypes; the annotations were only in the .c) */
	{
		g_autofree gchar *hpath = g_strdup_printf("%s/%s.h", tmp, base);
		g_autofree gchar *htext = tlw_test_read(hpath);

		if (htext == NULL || strstr(htext, "Returns: (transfer full)") == NULL) {
			g_test_message("%s: the -H header has no transfer annotations", c->name);
			g_test_fail();
			return;
		}
	}
	/* the -H header compiles on its own without a warning (regression: it
	 * once declared the static @internal functions and the hidden
	 * defaults initialisers of every module) */
	{
		g_autofree gchar *only = g_strdup_printf("printf '#include \"%s.h\"\\n' > hdr.c && gcc %s -I. -c hdr.c -o hdr.o",
			base, g_getenv("TLW_GEN_CFLAGS"));

		if (!shell_ok(tmp, only, "compiling the -H header alone"))
			return;
	}
	gir = g_strdup("g-ir-compiler Lib-1.0.gir -o Lib-1.0.typelib");
	if (!shell_ok(tmp, gir, "g-ir-compiler on the emitted GIR"))
		return;
	build = g_strdup_printf("gcc %s -I. -c '%s.c' -o lib.o && gcc %s -I. '%s' lib.o -o consumer %s",
		g_getenv("TLW_GEN_CFLAGS"), base, g_getenv("TLW_GEN_CFLAGS"), consumer, g_getenv("TLW_GEN_LIBS"));
	if (!shell_ok(tmp, build, "compiling the library and its C consumer"))
		return;
	{
		g_autofree gchar *exe = g_build_filename(tmp, "consumer", NULL);

		run_binary(c, exe);
	}
}

/*
 * test_manifest_case:
 *
 * manifest/NAME.yaml: `tallow manifest NAME.yaml` prints the resolved
 * manifest (NAME.out) or rejects it with the diagnostics in NAME.err.
 */
static void
test_manifest_case(
	gconstpointer   data
){
	const Case *c;
	g_autofree gchar *rel = NULL;
	g_autofree gchar *err_path = NULL;
	g_autofree gchar *out_path = NULL;
	const gchar *argv[4];
	TlwRun r;

	c = data;
	if (!c->compiler->render_sub) {
		g_test_skip("manifest is a tallow subcommand");
		return;
	}
	rel = g_strdup_printf("%s.yaml", c->name);
	err_path = side(c, "err");
	out_path = side(c, "out");
	argv[0] = c->compiler->path;
	argv[1] = "manifest";
	argv[2] = rel;
	argv[3] = NULL;
	tlw_test_run(argv, c->dir, NULL, 60, &r);
	if (g_file_test(err_path, G_FILE_TEST_EXISTS)) {
		if (r.status != 1) {
			g_test_message("%s: exited %d, expected a rejection (1)", c->name, r.status);
			g_test_fail();
		}
		tlw_test_golden(err_path, r.err);
	} else {
		if (r.status != 0) {
			g_test_message("%s: rejected:\n%s", c->name, r.err);
			g_test_fail();
		}
		tlw_test_golden(out_path, r.out);
	}
	tlw_run_clear(&r);
}

static void
test_case(
	gconstpointer   data
){
	const Case *c;
	g_autofree gchar *tlw = NULL;
	g_autofree gchar *src = NULL;
	g_autofree gchar *tmp = NULL;
	g_autofree gchar *c_file = NULL;
	g_autofree gchar *exe = NULL;
	g_autofree gchar *rel = NULL;
	g_autofree gchar *tag = NULL;
	TlwRun r;

	c = data;
	rel = g_strdup_printf("%s.tlw", c->name);
	tlw = g_build_filename(c->dir, rel, NULL);
	src = tlw_test_read(tlw);
	g_assert_nonnull(src);
	if (needs(src, "gtk") && g_strcmp0(g_getenv("TLW_TEST_GTK"), "1") != 0) {
		g_test_skip("GTK case (make test-gtk)");
		return;
	}
	/* tallow.num needs a runtime built with GMP and MPFR */
	if (needs(src, "gmp") && g_strcmp0(g_getenv("TLW_HAVE_GMP"), "1") != 0) {
		g_test_skip("needs a runtime built with GMP and MPFR");
		return;
	}
	/* capability sandbox cases (0.18) need a kernel with Landlock */
	if (needs(src, "landlock") && tlw_caps_landlock_abi() < 1) {
		g_test_skip("the kernel has no Landlock");
		return;
	}
	tag = g_strdup_printf("%s-%s-%s", c->compiler->name, c->kind, c->name);
	tmp = tlw_test_tmpdir(tag);

	/* explain: `tallow explain ARGS NAME.tlw` output equals NAME.out */
	if (strcmp(c->kind, "explain") == 0) {
		g_autofree gchar *args_path = side(c, "args");
		g_autofree gchar *args_text = tlw_test_read(args_path);
		g_autofree gchar *out_path = side(c, "out");
		g_autofree gchar *std = g_build_filename(TLW_TEST_SRCDIR, "std", NULL);
		g_autoptr(GPtrArray) argv = g_ptr_array_new_with_free_func(g_free);

		if (!c->compiler->render_sub) {
			g_test_skip("explain is a tallow subcommand");
			return;
		}
		g_ptr_array_add(argv, g_strdup(c->compiler->path));
		g_ptr_array_add(argv, g_strdup("explain"));
		g_ptr_array_add(argv, g_strdup("--std"));
		g_ptr_array_add(argv, g_strdup(std));
		if (args_text != NULL) {
			g_auto(GStrv) lines = g_strsplit(args_text, "\n", -1);
			guint i;

			for (i = 0; lines[i] != NULL; i++)
				if (lines[i][0] != '\0')
					g_ptr_array_add(argv, g_strdup(lines[i]));
		}
		g_ptr_array_add(argv, g_strdup(rel));
		g_ptr_array_add(argv, NULL);
		tlw_test_run((const gchar * const *)argv->pdata, c->dir, NULL, 60, &r);
		if (r.status != 0) {
			g_test_message("explain failed:\n%s", r.err);
			g_test_fail();
		}
		tlw_test_golden(out_path, r.out);
		tlw_run_clear(&r);
		return;
	}

	/* verify: `tallow verify NAME.tlw` prints NAME.out (needs a solver) */
	if (strcmp(c->kind, "verify") == 0) {
		g_autofree gchar *out_path = side(c, "out");
		g_autofree gchar *exit_path = side(c, "exit");
		g_autofree gchar *exit_text = tlw_test_read(exit_path);
		g_autofree gchar *z3 = g_find_program_in_path("z3");
		g_autofree gchar *cvc5 = g_find_program_in_path("cvc5");
		g_autofree gchar *args_path = side(c, "args");
		g_autofree gchar *args_text = tlw_test_read(args_path);
		g_autoptr(GPtrArray) argv = g_ptr_array_new_with_free_func(g_free);
		gint want;

		if (!c->compiler->render_sub) {
			g_test_skip("verify is a tallow subcommand");
			return;
		}
		if (z3 == NULL && cvc5 == NULL && g_getenv("TALLOW_SMT") == NULL) {
			g_test_skip("no SMT solver (z3 or cvc5)");
			return;
		}
		want = exit_text != NULL ? (gint)g_ascii_strtoll(exit_text, NULL, 10) : 0;
		g_ptr_array_add(argv, g_strdup(c->compiler->path));
		g_ptr_array_add(argv, g_strdup("verify"));
		if (args_text != NULL) {
			g_auto(GStrv) lines = g_strsplit(args_text, "\n", -1);
			guint i;

			for (i = 0; lines[i] != NULL; i++)
				if (lines[i][0] != '\0')
					g_ptr_array_add(argv, g_strdup(lines[i]));
		}
		g_ptr_array_add(argv, g_strdup(rel));
		g_ptr_array_add(argv, NULL);
		tlw_test_run((const gchar * const *)argv->pdata, c->dir, NULL, 300, &r);
		if (r.status != want) {
			g_test_message("verify exited %d, expected %d:\n%s%s", r.status, want, r.out, r.err);
			g_test_fail();
		}
		tlw_test_golden(out_path, r.out);
		tlw_run_clear(&r);
		return;
	}

	/* fuzz (0.29): `tallow fuzz ARGS NAME.tlw` prints NAME.out; the harness
	 * is cached under the case's own temporary directory */
	if (strcmp(c->kind, "fuzz") == 0) {
		g_autofree gchar *out_path = side(c, "out");
		g_autofree gchar *exit_path = side(c, "exit");
		g_autofree gchar *exit_text = tlw_test_read(exit_path);
		g_autofree gchar *args_path = side(c, "args");
		g_autofree gchar *args_text = tlw_test_read(args_path);
		g_autofree gchar *cache_env = g_strdup_printf("XDG_CACHE_HOME=%s/cache", tmp);
		g_autoptr(GPtrArray) argv = g_ptr_array_new_with_free_func(g_free);
		gint want;

		if (!c->compiler->render_sub) {
			g_test_skip("fuzz is a tallow subcommand");
			return;
		}
		want = exit_text != NULL ? (gint)g_ascii_strtoll(exit_text, NULL, 10) : 0;
		g_ptr_array_add(argv, g_strdup("env"));
		g_ptr_array_add(argv, g_strdup(cache_env));
		g_ptr_array_add(argv, g_strdup(c->compiler->path));
		g_ptr_array_add(argv, g_strdup("fuzz"));
		if (args_text != NULL) {
			g_auto(GStrv) lines = g_strsplit(args_text, "\n", -1);
			guint i;

			for (i = 0; lines[i] != NULL; i++)
				if (lines[i][0] != '\0')
					g_ptr_array_add(argv, g_strdup(lines[i]));
		}
		g_ptr_array_add(argv, g_strdup(rel));
		g_ptr_array_add(argv, NULL);
		tlw_test_run((const gchar * const *)argv->pdata, c->dir, NULL, 300, &r);
		if (r.status != want) {
			g_test_message("fuzz exited %d, expected %d:\n%s%s", r.status, want, r.out, r.err);
			g_test_fail();
		}
		tlw_test_golden(out_path, r.out);
		tlw_run_clear(&r);
		return;
	}

	/* fmt: `tallow fmt NAME.tlw` prints NAME.out */
	if (strcmp(c->kind, "fmt") == 0) {
		g_autofree gchar *out_path = side(c, "out");
		const gchar *argv[4];

		if (!c->compiler->render_sub) {
			g_test_skip("fmt is a tallow subcommand");
			return;
		}
		argv[0] = c->compiler->path;
		argv[1] = "fmt";
		argv[2] = rel;
		argv[3] = NULL;
		tlw_test_run(argv, c->dir, NULL, 60, &r);
		if (r.status != 0) {
			g_test_message("fmt failed:\n%s", r.err);
			g_test_fail();
		}
		tlw_test_golden(out_path, r.out);
		tlw_run_clear(&r);
		return;
	}

	/* errors: must fail with exactly the expected diagnostics */
	if (strcmp(c->kind, "errors") == 0) {
		g_autofree gchar *per = NULL;
		g_autofree gchar *errp = NULL;
		g_autofree gchar *ext = NULL;

		tlw_test_render(c->compiler, rel, c->dir, NULL, &r);
		if (r.status == 0) {
			g_test_message("%s: accepted, but it must be rejected", c->name);
			g_test_fail();
		}
		ext = g_strdup_printf("%s.err", c->compiler->name);
		per = side(c, ext);
		errp = g_file_test(per, G_FILE_TEST_EXISTS) ? g_strdup(per) : side(c, "err");
		tlw_test_golden(errp, r.err);
		tlw_run_clear(&r);
		return;
	}

	/* a library with a C consumer: -H and --gir, g-ir-compiler, link, run */
	if (strcmp(c->kind, "gir") == 0 && c->compiler->render_sub) {
		g_autofree gchar *consumer = side(c, "consumer.c");

		if (g_file_test(consumer, G_FILE_TEST_EXISTS)) {
			test_library(c, tlw, tmp, consumer);
			return;
		}
	}
	c_file = g_build_filename(tmp, "out.c", NULL);
	exe = g_build_filename(tmp, "prog", NULL);
	{
		g_autofree gchar *flags_path = side(c, "flags");
		g_autofree gchar *flags = tlw_test_read(flags_path);

		tlw_test_render_flags(c->compiler, tlw, c->dir, c_file, flags, &r);
	}
	if (r.status != 0) {
		g_test_message("%s: %s failed to render:\n%s", c->name, c->compiler->name, r.err);
		g_test_fail();
		tlw_run_clear(&r);
		return;
	}
	tlw_run_clear(&r);

	if (strcmp(c->kind, "lowering") == 0) {
		g_autofree gchar *ext = g_strdup_printf("%s.c", c->compiler->name);
		g_autofree gchar *golden = side(c, ext);
		g_autofree gchar *code = tlw_test_read(c_file);
		g_autofree gchar *norm = NULL;
		g_autofree gchar *abs_prefix = NULL;

		/* drop the absolute path baked into the header comment */
		abs_prefix = g_strdup_printf("%s/", c->dir);
		{
			GString *s;

			s = g_string_new(code);
			g_string_replace(s, abs_prefix, "", 0);
			norm = g_string_free_and_steal(s);
		}
		tlw_test_golden(golden, norm);
	}

	{
		g_autofree gchar *pkgs_path = side(c, "pkgs");
		g_autofree gchar *pkgs = tlw_test_read(pkgs_path);

		if (pkgs != NULL)
			g_strstrip(pkgs);
		/* `@lua` is the Lua package tallow was built with */
		if (pkgs != NULL && strstr(pkgs, "@lua") != NULL) {
			const gchar *lua = g_getenv("TLW_LUA_PKG");
			GString *s;

			if (lua == NULL || lua[0] == '\0') {
				g_test_skip("tallow was built without Lua");
				return;
			}
			s = g_string_new(pkgs);
			g_string_replace(s, "@lua", lua, 0);
			g_free(pkgs);
			pkgs = g_string_free(s, FALSE);
		}
		tlw_test_build_c_pkgs(c_file, exe, pkgs, &r);
	}
	if (r.status != 0) {
		g_test_message("%s: generated C does not compile warning-free:\n%s", c->name, r.err);
		g_test_fail();
		tlw_run_clear(&r);
		return;
	}
	tlw_run_clear(&r);
	{
		g_autofree gchar *out_path = side(c, "out");

		if ((strcmp(c->kind, "lowering") != 0 && strcmp(c->kind, "gir") != 0) ||
		    g_file_test(out_path, G_FILE_TEST_EXISTS))
			run_binary(c, exe);
	}
}

static void
add_dir(
	const TlwCompiler  *compiler,
	const gchar        *kind,
	GPtrArray          *keep
){
	const gchar *suffix;
	gsize slen;
	g_autofree gchar *dir = NULL;
	g_autoptr(GDir) d = NULL;
	g_autoptr(GPtrArray) names = NULL;
	const gchar *e;
	guint i;

	dir = g_build_filename(TLW_TEST_SRCDIR, "tests", "corpus", kind, NULL);
	d = g_dir_open(dir, 0, NULL);
	if (d == NULL)
		return;
	names = g_ptr_array_new_with_free_func(g_free);
	/* manifest cases are tallow.yaml documents, every other kind .tlw */
	suffix = strcmp(kind, "manifest") == 0 ? ".yaml" : ".tlw";
	slen = strlen(suffix);
	while ((e = g_dir_read_name(d)) != NULL)
		if (g_str_has_suffix(e, suffix))
			g_ptr_array_add(names, g_strndup(e, strlen(e) - slen));
	g_ptr_array_sort_values(names, (GCompareFunc)strcmp);
	for (i = 0; i < names->len; i++) {
		Case *c;
		g_autofree gchar *path = NULL;

		c = g_new0(Case, 1);
		c->compiler = compiler;
		c->kind = g_strdup(kind);
		c->dir = g_strdup(dir);
		c->name = g_strdup(g_ptr_array_index(names, i));
		g_ptr_array_add(keep, c);
		path = g_strdup_printf("/corpus/%s/%s/%s", compiler->name, kind, c->name);
		g_test_add_data_func(path, c, strcmp(kind, "manifest") == 0 ? test_manifest_case : test_case);
	}
}

static void
free_case(
	gpointer    p
){
	Case *c;

	c = p;
	g_free(c->kind);
	g_free(c->dir);
	g_free(c->name);
	g_free(c);
}

int
main(
	int     argc,
	char  **argv
){
	const TlwCompiler *compilers;
	g_autoptr(GPtrArray) keep = NULL;
	guint n;
	guint i;
	gint rc;

	g_test_init(&argc, &argv, NULL);
	keep = g_ptr_array_new_with_free_func(free_case);
	compilers = tlw_test_compilers(&n);
	for (i = 0; i < n; i++) {
		add_dir(&compilers[i], "run", keep);
		add_dir(&compilers[i], "leaks", keep);
		add_dir(&compilers[i], "errors", keep);
		add_dir(&compilers[i], "lowering", keep);
		add_dir(&compilers[i], "gir", keep);
		add_dir(&compilers[i], "explain", keep);
		add_dir(&compilers[i], "fmt", keep);
		add_dir(&compilers[i], "verify", keep);
		add_dir(&compilers[i], "fuzz", keep);
		add_dir(&compilers[i], "manifest", keep);
	}
	rc = g_test_run();
	return rc;
}
