/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * test-cli.c - command-line behaviour of tallow (and tallowc): help with
 * examples, version, license, usage errors and exit codes,
 * `tallow build` producing a runnable program, `tallow run` (and --watch)
 * and tallow.yaml projects.
 */

#include "tlw-test.h"

#include <gio/gio.h>
#include <signal.h>
#include <stdarg.h>
#include <string.h>

static void
run_args(
	const gchar    *bin,
	const gchar    *a1,
	const gchar    *a2,
	TlwRun         *r
){
	const gchar *argv[4];

	argv[0] = bin;
	argv[1] = a1;
	argv[2] = a2;
	argv[3] = NULL;
	tlw_test_run(argv, NULL, NULL, 60, r);
}

static void
test_info_flags(
	gconstpointer   data
){
	const TlwCompiler *c;
	TlwRun r;

	c = data;
	run_args(c->path, "--help", NULL, &r);
	g_assert_cmpint(r.status, ==, 0);
	g_assert_nonnull(strstr(r.out, "Examples:"));
	g_assert_nonnull(strstr(r.out, "Tallow Ain't Like Lame Obsolete Wrappers"));
	tlw_run_clear(&r);

	run_args(c->path, "--version", NULL, &r);
	g_assert_cmpint(r.status, ==, 0);
	g_assert_true(g_str_has_prefix(r.out, c->name));
	tlw_run_clear(&r);

	run_args(c->path, "--license", NULL, &r);
	g_assert_cmpint(r.status, ==, 0);
	g_assert_nonnull(strstr(r.out, "GNU Affero General Public License"));
	tlw_run_clear(&r);
}

static void
test_usage_errors(
	gconstpointer   data
){
	const TlwCompiler *c;
	TlwRun r;

	c = data;
	/* no file: usage error 2 */
	run_args(c->path, NULL, NULL, &r);
	g_assert_cmpint(r.status, ==, 2);
	tlw_run_clear(&r);
	run_args(c->path, "--bogus-option", "x.tlw", &r);
	g_assert_cmpint(r.status, ==, 2);
	tlw_run_clear(&r);
	/* unreadable file: compile error 1 with E0802 */
	if (c->render_sub)
		run_args(c->path, "check", "/nonexistent/x.tlw", &r);
	else
		run_args(c->path, "--check", "/nonexistent/x.tlw", &r);
	g_assert_cmpint(r.status, ==, 1);
	g_assert_nonnull(strstr(r.err, "E0802"));
	tlw_run_clear(&r);
}

/* `tallow explain E0613` explains a diagnostic code; unknown codes fail */
static void
test_explain_code(
	void
){
	const TlwCompiler *list;
	guint n;
	guint i;

	list = tlw_test_compilers(&n);
	for (i = 0; i < n; i++) {
		TlwRun r;

		if (!list[i].render_sub)
			continue;
		run_args(list[i].path, "explain", "E0613", &r);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_true(g_str_has_prefix(r.out, "E0613: value changed while it is borrowed"));
		g_assert_nonnull(strstr(r.out, "Fix:"));
		tlw_run_clear(&r);
		/* a code with no long text still has its title */
		run_args(list[i].path, "explain", "E0101", &r);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_nonnull(strstr(r.out, "unexpected character"));
		tlw_run_clear(&r);
		run_args(list[i].path, "explain", "E9999", &r);
		g_assert_cmpint(r.status, ==, 1);
		tlw_run_clear(&r);
	}
}

static void
test_build(
	void
){
	const TlwCompiler *list;
	guint n;
	guint i;

	list = tlw_test_compilers(&n);
	for (i = 0; i < n; i++) {
		g_autofree gchar *dir = NULL;
		g_autofree gchar *exe = NULL;
		g_autofree gchar *src = NULL;
		const gchar *argv[7];
		TlwRun r;

		if (!list[i].render_sub)
			continue;
		dir = tlw_test_tmpdir("cli-build");
		exe = g_build_filename(dir, "hello", NULL);
		src = g_build_filename(TLW_TEST_SRCDIR, "tests", "corpus", "run", "hello.tlw", NULL);
		argv[0] = list[i].path;
		argv[1] = "build";
		argv[2] = src;
		argv[3] = "-o";
		argv[4] = exe;
		argv[5] = NULL;
		tlw_test_run(argv, NULL, NULL, 120, &r);
		if (r.status != 0)
			g_error("tallow build failed:\n%s", r.err);
		tlw_run_clear(&r);
		argv[0] = exe;
		argv[1] = NULL;
		tlw_test_run(argv, NULL, NULL, 30, &r);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_cmpstr(r.out, ==, "hello, world\n");
		tlw_run_clear(&r);
	}
}

/*
 * test_imported_modules_link_twice:
 *
 * Two renders that import the same modules link into one program
 * (0.41.0): the C of every imported module (tallow.math's functions and
 * constants, tallow.money's Money and MoneyError; a shared module's
 * constants, struct and sum helpers, impl vtable, GError quark and GEnum
 * type) is static, and only each root module's own functions stay
 * external, for main.c to call. The -H header of a render names none of
 * the static functions, so main.c can include it.
 */
static void
test_imported_modules_link_twice(
	void
){
	const TlwCompiler *list;
	guint n;
	guint i;

	list = tlw_test_compilers(&n);
	for (i = 0; i < n; i++) {
		g_autofree gchar *dir = NULL;
		g_autofree gchar *kit_dir = NULL;
		g_autofree gchar *kit = NULL;
		g_autofree gchar *main_c = NULL;
		g_autofree gchar *cmd = NULL;
		const gchar *roots[2] = { "a", "b" };
		const gchar *argv[11];
		guint k;
		TlwRun r;

		if (!list[i].render_sub)
			continue;
		dir = tlw_test_tmpdir("cli-imported-modules-link-twice");
		kit_dir = g_build_filename(dir, "shop", NULL);
		g_assert_cmpint(g_mkdir_with_parents(kit_dir, 0755), ==, 0);
		kit = g_build_filename(kit_dir, "kit.tlw", NULL);
		g_assert_true(g_file_set_contents(kit,
			"module shop.kit;\n\n"
			"let LIMIT: i64 = 10;\nlet LABEL: str = \"kit\";\n\n"
			"@gerror\ntype KitError = Empty | Full;\n\n"
			"@gtype\ntype Size = Small | Large;\n\n"
			"type Shape = Circle { r: i64 } | Square { side: i64 };\n\n"
			"struct Box {\n\tname: own str,\n\tcount: i64,\n}\n\n"
			"iface Named {\n\tfn label(self: Self) -> own str;\n}\n\n"
			"impl Named for Box {\n\tfn label(self: Box) -> own str = self.name.dup();\n}\n\n"
			"fn box_new(name: str, count: i64) -> own Box ! GError {\n"
			"\tif count > LIMIT {\n\t\tfail(KitError.Full.error(\"too many: ${count}\"));\n\t}\n"
			"\treturn Box { name = name.dup(), count = count };\n}\n\n"
			"fn area(s: Shape) -> i64 = match s {\n"
			"\tCircle { r } => 3 * r * r,\n\tSquare { side } => side * side,\n};\n\n"
			"fn size_of(n: i64) -> Size = match n > 5 {\n\ttrue => .large,\n\tfalse => .small,\n};\n", -1, NULL));
		for (k = 0; k < G_N_ELEMENTS(roots); k++) {
			g_autofree gchar *tlw_name = g_strdup_printf("%s.tlw", roots[k]);
			g_autofree gchar *c_name = g_strdup_printf("%s.c", roots[k]);
			g_autofree gchar *h_name = g_strdup_printf("%s.h", roots[k]);
			g_autofree gchar *path = g_build_filename(dir, tlw_name, NULL);
			g_autofree gchar *src = g_strdup_printf(
				"module %s;\nimport tallow.math;\nimport tallow.money;\nimport shop.kit;\n\n"
				"fn magnitude(x: i64) -> i64 = abs(x);\n\n"
				"pure fn price_minor(text: str) -> i64 ! GError = money_parse(text)?.minor();\n\n"
				"fn check(n: i64) -> i64 ! GError {\n"
				"\tlet b = box_new(LABEL, n)?;\n"
				"\tlet s: Shape = Shape.Square { side = b.count };\n"
				"\treturn area(s) + (size_of(n) as i64);\n}\n",
				roots[k]);

			g_assert_true(g_file_set_contents(path, src, -1, NULL));
			argv[0] = list[i].path;
			argv[1] = "render";
			argv[2] = "--no-line";
			argv[3] = "-I";
			argv[4] = ".";
			argv[5] = "-H";
			argv[6] = h_name;
			argv[7] = tlw_name;
			argv[8] = "-o";
			argv[9] = c_name;
			argv[10] = NULL;
			tlw_test_run(argv, dir, NULL, 60, &r);
			if (r.status != 0)
				g_error("tallow render %s failed:\n%s", tlw_name, r.err);
			tlw_run_clear(&r);
		}
		main_c = g_build_filename(dir, "main.c", NULL);
		g_assert_true(g_file_set_contents(main_c,
			"#include \"a.h\"\n\n"
			"gint64 b_magnitude(gint64 x);\n"
			"gboolean b_price_minor(const gchar *text, gint64 *out_result, GError **error);\n"
			"gboolean b_check(gint64 n, gint64 *out_result, GError **error);\n\n"
			"int\nmain(\n\tvoid\n){\n"
			"\tGError *error = NULL;\n\tgint64 v = 0;\n\n"
			"\tif (!a_check(3, &v, &error))\n\t\treturn 1;\n"
			"\tg_print(\"a %\" G_GINT64_FORMAT \" %\" G_GINT64_FORMAT \"\\n\", v, a_magnitude(-7));\n"
			"\tif (b_check(20, &v, &error))\n\t\treturn 1;\n"
			"\tg_print(\"b %s %\" G_GINT64_FORMAT \"\\n\", error->message, b_magnitude(-8));\n"
			"\tg_clear_error(&error);\n"
			"\tif (!a_price_minor(\"12.34 EUR\", &v, &error))\n\t\treturn 1;\n"
			"\tg_print(\"a %\" G_GINT64_FORMAT \"\\n\", v);\n"
			"\tif (b_price_minor(\"12.34\", &v, &error))\n\t\treturn 1;\n"
			"\tg_print(\"b %s\\n\", error->message);\n"
			"\tg_clear_error(&error);\n\treturn 0;\n}\n", -1, NULL));
		cmd = g_strdup_printf("gcc %s -o prog a.c b.c main.c %s", g_getenv("TLW_GEN_CFLAGS"), g_getenv("TLW_GEN_LIBS"));
		argv[0] = "/bin/sh";
		argv[1] = "-c";
		argv[2] = cmd;
		argv[3] = NULL;
		tlw_test_run(argv, dir, NULL, 120, &r);
		if (r.status != 0)
			g_error("two renders that import the same modules do not link into one program:\n%s", r.err);
		tlw_run_clear(&r);
		argv[0] = "./prog";
		argv[1] = NULL;
		tlw_test_run(argv, dir, NULL, 30, &r);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_cmpstr(r.out, ==, "a 9 7\nb too many: 20 8\na 1234\nb `12.34` is no amount with its currency (like `12.34 EUR`)\n");
		tlw_run_clear(&r);
	}
}

/*
 * test_export_imports:
 *
 * C that calls an imported module's function through the -H header
 * (0.41.0): with --export-imports the header declares it and the program
 * links and runs; without the flag the header leaves it out, the render
 * has it static, and the same C does not link.
 */
static void
test_export_imports(
	void
){
	const TlwCompiler *list;
	guint n;
	guint i;

	list = tlw_test_compilers(&n);
	for (i = 0; i < n; i++) {
		g_autofree gchar *dir = NULL;
		g_autofree gchar *part = NULL;
		g_autofree gchar *root = NULL;
		g_autofree gchar *main_c = NULL;
		g_autofree gchar *cmd = NULL;
		guint exported;

		if (!list[i].render_sub)
			continue;
		dir = tlw_test_tmpdir("cli-export-imports");
		part = g_build_filename(dir, "part.tlw", NULL);
		root = g_build_filename(dir, "root.tlw", NULL);
		main_c = g_build_filename(dir, "main.c", NULL);
		g_assert_true(g_file_set_contents(part,
			"module part;\n\nfn twice(x: i64) -> i64 = x + x;\n", -1, NULL));
		g_assert_true(g_file_set_contents(root,
			"module root;\nimport part;\n\nfn four(x: i64) -> i64 = twice(twice(x));\n", -1, NULL));
		/* the prototype is main.c's own, so only the linkage decides */
		g_assert_true(g_file_set_contents(main_c,
			"#include \"root.h\"\n\ngint64 part_twice(gint64 x);\n\n"
			"int\nmain(\n\tvoid\n){\n"
			"\treturn (part_twice(4) == 8 && root_four(2) == 8) ? 0 : 1;\n}\n", -1, NULL));
		cmd = g_strdup_printf("gcc %s -o prog root.c main.c %s", g_getenv("TLW_GEN_CFLAGS"), g_getenv("TLW_GEN_LIBS"));
		for (exported = 0; exported < 2; exported++) {
			g_autofree gchar *h_path = g_build_filename(dir, "root.h", NULL);
			g_autofree gchar *header = NULL;
			const gchar *argv[12];
			guint k = 0;
			TlwRun r;

			argv[k++] = list[i].path;
			argv[k++] = "render";
			argv[k++] = "--no-line";
			argv[k++] = "-I";
			argv[k++] = ".";
			if (exported)
				argv[k++] = "--export-imports";
			argv[k++] = "-H";
			argv[k++] = "root.h";
			argv[k++] = "root.tlw";
			argv[k++] = "-o";
			argv[k++] = "root.c";
			argv[k] = NULL;
			tlw_test_run(argv, dir, NULL, 60, &r);
			if (r.status != 0)
				g_error("tallow render root.tlw failed:\n%s", r.err);
			tlw_run_clear(&r);
			g_assert_true(g_file_get_contents(h_path, &header, NULL, NULL));
			g_assert_nonnull(strstr(header, "root_four("));
			g_assert_cmpint(strstr(header, "part_twice(") != NULL, ==, exported != 0);

			argv[0] = "/bin/sh";
			argv[1] = "-c";
			argv[2] = cmd;
			argv[3] = NULL;
			tlw_test_run(argv, dir, NULL, 120, &r);
			if (exported && r.status != 0)
				g_error("C that calls an imported function does not build with --export-imports:\n%s", r.err);
			if (!exported) {
				g_assert_cmpint(r.status, !=, 0);
				g_assert_nonnull(strstr(r.err, "part_twice"));
			}
			tlw_run_clear(&r);
			if (!exported)
				continue;
			argv[0] = "./prog";
			argv[1] = NULL;
			tlw_test_run(argv, dir, NULL, 30, &r);
			g_assert_cmpint(r.status, ==, 0);
			tlw_run_clear(&r);
		}
	}
}

/*
 * test_build_gir:
 *
 * `tallow build` links the pkg-config packages named by every imported GIR
 * repository: a GTK 4 program builds with no extra flags. Skipped without
 * gtk4-devel; the program prints "no display" or, when GTK finds a
 * display anyway, "built".
 */
static void
test_build_gir(
	void
){
	const TlwCompiler *list;
	guint n;
	guint i;
	gint status;

	if (!g_spawn_command_line_sync("pkg-config --exists gtk4", NULL, NULL, &status, NULL) ||
	    !g_spawn_check_wait_status(status, NULL)) {
		g_test_skip("gtk4 development files not installed");
		return;
	}
	list = tlw_test_compilers(&n);
	for (i = 0; i < n; i++) {
		g_autofree gchar *dir = NULL;
		g_autofree gchar *exe = NULL;
		g_autofree gchar *src = NULL;
		const gchar *argv[8];
		TlwRun r;

		if (!list[i].render_sub)
			continue;
		dir = tlw_test_tmpdir("cli-build-gir");
		exe = g_build_filename(dir, "window", NULL);
		src = g_build_filename(TLW_TEST_SRCDIR, "tests", "corpus", "gir", "gtk_window.tlw", NULL);
		argv[0] = list[i].path;
		argv[1] = "build";
		argv[2] = src;
		argv[3] = "-o";
		argv[4] = exe;
		argv[5] = NULL;
		tlw_test_run(argv, NULL, NULL, 300, &r);
		if (r.status != 0)
			g_error("tallow build of a GTK program failed:\n%s", r.err);
		tlw_run_clear(&r);
		argv[0] = "env";
		argv[1] = "-u";
		argv[2] = "DISPLAY";
		argv[3] = "-u";
		argv[4] = "WAYLAND_DISPLAY";
		argv[5] = exe;
		argv[6] = NULL;
		tlw_test_run(argv, NULL, NULL, 30, &r);
		g_assert_cmpint(r.status, ==, 0);
		/* GTK may still find a compositor socket without the variables */
		g_assert_true(g_strcmp0(r.out, "no display\n") == 0 || g_strcmp0(r.out, "built\n") == 0);
		tlw_run_clear(&r);
	}
}

/*
 * test_gir_units:
 *
 * Units of measure in the GIR (0.35): a unit-carrying parameter, result
 * and property get an <attribute name="tallow.unit"> beside their type,
 * which g-ir-compiler keeps in the typelib (and g-ir-generate shows when
 * installed).
 */
static void
test_gir_units(
	void
){
	const TlwCompiler *list;
	guint n;
	guint i;

	if (!g_spawn_command_line_sync("g-ir-compiler --version", NULL, NULL, NULL, NULL)) {
		g_test_skip("g-ir-compiler not installed");
		return;
	}
	list = tlw_test_compilers(&n);
	for (i = 0; i < n; i++) {
		g_autofree gchar *dir = NULL;
		g_autofree gchar *src = NULL;
		g_autofree gchar *girp = NULL;
		g_autofree gchar *gir = NULL;
		const gchar *argv[10];
		TlwRun r;

		if (!list[i].render_sub)
			continue;
		dir = tlw_test_tmpdir("cli-gir-units");
		src = g_build_filename(dir, "phys.tlw", NULL);
		girp = g_build_filename(dir, "Phys-1.0.gir", NULL);
		g_assert_true(g_file_set_contents(src,
			"module phys.lib prefix \"phys\";\n\nunit m;\nunit s;\n\n"
			"@gtype(final)\nstruct Car {\n\t@prop speed: f64<m/s> = 0.0<m/s>,\n}\n\n"
			"fn car_new() -> own Car = Car {};\n\n"
			"fn travel(v: f64<m/s>, t: f64<s>) -> f64<m> = v * t;\n\n"
			"fn main() {\n}\n", -1, NULL));
		argv[0] = list[i].path;
		argv[1] = "render";
		argv[2] = "phys.tlw";
		argv[3] = "-o";
		argv[4] = "phys.c";
		argv[5] = "--gir";
		argv[6] = "Phys-1.0.gir";
		argv[7] = NULL;
		tlw_test_run(argv, dir, NULL, 60, &r);
		if (r.status != 0)
			g_error("tallow render --gir failed:\n%s", r.err);
		tlw_run_clear(&r);
		g_assert_true(g_file_get_contents(girp, &gir, NULL, NULL));
		g_assert_nonnull(strstr(gir, "<parameter name=\"v\" transfer-ownership=\"none\"><attribute name=\"tallow.unit\" value=\"m/s\"/>"));
		g_assert_nonnull(strstr(gir, "<parameter name=\"t\" transfer-ownership=\"none\"><attribute name=\"tallow.unit\" value=\"s\"/>"));
		g_assert_nonnull(strstr(gir, "<return-value transfer-ownership=\"none\"><attribute name=\"tallow.unit\" value=\"m\"/>"));
		g_assert_nonnull(strstr(gir, "getter=\"get_speed\" setter=\"set_speed\"><attribute name=\"tallow.unit\" value=\"m/s\"/>"));
		argv[0] = "g-ir-compiler";
		argv[1] = "Phys-1.0.gir";
		argv[2] = "-o";
		argv[3] = "Phys-1.0.typelib";
		argv[4] = NULL;
		tlw_test_run(argv, dir, NULL, 60, &r);
		if (r.status != 0)
			g_error("g-ir-compiler rejected the unit attributes:\n%s", r.err);
		tlw_run_clear(&r);
		if (g_spawn_command_line_sync("g-ir-generate --version", NULL, NULL, NULL, NULL)) {
			argv[0] = "g-ir-generate";
			argv[1] = "Phys-1.0.typelib";
			argv[2] = NULL;
			tlw_test_run(argv, dir, NULL, 60, &r);
			g_assert_cmpint(r.status, ==, 0);
			g_assert_nonnull(strstr(r.out, "<attribute name=\"tallow.unit\" value=\"m/s\"/>"));
			tlw_run_clear(&r);
		}
	}
}

/*
 * test_run:
 *
 * `tallow run` builds into $XDG_CACHE_HOME/tallow/run, passes the
 * remaining arguments and returns the program's status; a second run
 * reuses the binary and an edited source builds a new one.
 */
/* run `tallow ARGS...` (NULL-terminated) in cwd with $XDG_CACHE_HOME set */
static void
run_in(
	const gchar    *tallow,
	const gchar    *cwd,
	const gchar    *cache_env,
	TlwRun         *r,
	...
){
	g_autoptr(GPtrArray) argv = g_ptr_array_new();
	const gchar *a;
	va_list ap;

	g_ptr_array_add(argv, (gpointer)"env");
	g_ptr_array_add(argv, (gpointer)cache_env);
	g_ptr_array_add(argv, (gpointer)tallow);
	va_start(ap, r);
	while ((a = va_arg(ap, const gchar *)) != NULL)
		g_ptr_array_add(argv, (gpointer)a);
	va_end(ap);
	g_ptr_array_add(argv, NULL);
	tlw_test_run((const gchar * const *)argv->pdata, cwd, NULL, 300, r);
}

/* a program whose one contract holds or not with the expression put in */
#define MID_PROOF \
	"@critical\npure fn mid(lo: i64, hi: i64) -> i64\n\trequires lo >= 0 && lo <= hi\n" \
	"\tensures result >= lo && result <= hi\n{\n\treturn %s;\n}\n\nfn main() {\n\tprint(\"${mid(1, 9)}\");\n}\n"

/*
 * test_strict:
 *
 * strict mode (0.40): a project's `strict: true` (or --strict) makes every
 * warning an error, refuses --overflow=wrap and, with a solver, proves the
 * contracts of `@critical` functions (E1704); check --unsafe-report prints
 * where the program steps past the checks.
 */
static void
test_strict(
	void
){
	static const gchar *const lib =
		"module keys;\n\n@secret newtype Key = str;\n\nfn key_make() -> own Key {\n\tlet a: ?i64 = 5;\n"
		"\tprint(\"${a.unwrap()}\");\n\treturn Key(\"abc\".dup());\n}\n";
	static const gchar *const root =
		"import keys;\nimport tallow.math as M;\n\nextern fn c_abs(n: int) -> int = \"abs\";\n\n"
		"fn pid() -> i64 = inline c () -> i64 {\n\treturn 7;\n}\n\n"
		"fn main() {\n\tlet k = key_make();\n\tunsafe {\n\t\tprint(\"${c_abs(1)}\");\n\t}\n"
		"\tprint(\"${k.expose().len()} ${pid()} ${M.wrapping_add(1, 2)} ${\"4\".parse_i64().expect(\"a literal\")}\");\n}\n";
	static const gchar *const report =
		"total: 7\ncounts:\n  inline c: 1\n  inline lua: 0\n  inline bash: 0\n  extern fn: 1\n  unsafe: 1\n"
		"  wrapping: 1\n  unwrap: 1\n  expect: 1\n  expose: 1\nplaces:\n";
	const TlwCompiler *list;
	guint n;
	guint i;

	list = tlw_test_compilers(&n);
	for (i = 0; i < n; i++) {
		g_autofree gchar *dir = NULL;
		g_autofree gchar *cache = NULL;
		g_autofree gchar *src = NULL;
		g_autofree gchar *yaml = NULL;
		g_autofree gchar *main_file = NULL;
		g_autofree gchar *keys_file = NULL;
		g_autofree gchar *one = NULL;
		g_autofree gchar *z3 = g_find_program_in_path("z3");
		g_autofree gchar *cvc5 = g_find_program_in_path("cvc5");
		TlwRun r;

		if (!list[i].render_sub)
			continue;
		dir = tlw_test_tmpdir("cli-strict");
		cache = g_strdup_printf("XDG_CACHE_HOME=%s/cache", dir);
		src = g_build_filename(dir, "src", NULL);
		yaml = g_build_filename(dir, "tallow.yaml", NULL);
		main_file = g_build_filename(src, "main.tlw", NULL);
		keys_file = g_build_filename(src, "keys.tlw", NULL);
		one = g_build_filename(dir, "one.tlw", NULL);
		g_assert_cmpint(g_mkdir_with_parents(src, 0755), ==, 0);
		g_assert_true(g_file_set_contents(main_file, root, -1, NULL));
		g_assert_true(g_file_set_contents(keys_file, lib, -1, NULL));

		/* a warning is a warning without strict ... */
		g_assert_true(g_file_set_contents(yaml, "name: demo\n", -1, NULL));
		run_in(list[i].path, dir, cache, &r, "check", NULL);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_nonnull(strstr(r.err, "warning[W1701]"));
		tlw_run_clear(&r);
		run_in(list[i].path, dir, cache, &r, "check", "--unsafe-report", NULL);
		g_assert_cmpint(r.status, ==, 0);
		if (strstr(r.out, report) == NULL)
			g_error("unexpected report:\n%s", r.out);
		g_assert_nonnull(strstr(r.out, "    line: 6\n    kind: inline c\n    what: pid\n"));
		g_assert_nonnull(strstr(r.out, "    line: 4\n    kind: extern fn\n    what: abs\n"));
		g_assert_nonnull(strstr(r.out, "    kind: expose\n    what: Key\n"));
		g_assert_nonnull(strstr(r.out, "src/keys.tlw\n    line: 7\n    kind: unwrap\n"));
		tlw_run_clear(&r);

		/* ... and an error with it, from the manifest or the command line;
		 * a program cached without strict is checked again */
		run_in(list[i].path, dir, cache, &r, "run", NULL);
		g_assert_cmpint(r.status, ==, 0);
		tlw_run_clear(&r);
		run_in(list[i].path, dir, cache, &r, "check", "--strict", NULL);
		g_assert_cmpint(r.status, ==, 1);
		tlw_run_clear(&r);
		g_assert_true(g_file_set_contents(yaml, "name: demo\nstrict: true\n", -1, NULL));
		run_in(list[i].path, dir, cache, &r, "run", NULL);
		g_assert_cmpint(r.status, ==, 1);
		g_assert_nonnull(strstr(r.err, "keys.tlw:7:13: error[W1701]"));
		g_assert_nonnull(strstr(r.err, "tallow: 1 error\n"));
		tlw_run_clear(&r);
		run_in(list[i].path, dir, cache, &r, "build", "--overflow=wrap", NULL);
		g_assert_cmpint(r.status, !=, 0);
		g_assert_nonnull(strstr(r.err, "refused in strict mode"));
		tlw_run_clear(&r);

		/* the harness tallow fuzz writes is held to strict mode too */
		g_assert_true(g_file_set_contents(one,
			"pure fn up(n: i64) -> i64\n\trequires n < 100\n\tensures result > n\n{\n\treturn n + 1;\n}\n\nfn main() {\n"
			"\tprint(\"${up(1)}\");\n}\n", -1, NULL));
		run_in(list[i].path, dir, cache, &r, "fuzz", "--strict", "--seed", "1", "--runs", "5", one, NULL);
		if (r.status != 0 || strstr(r.err, "W17") != NULL)
			g_error("fuzz --strict: exit %d\n%s%s", r.status, r.out, r.err);
		tlw_run_clear(&r);

		/* @critical: the contract is proved, or the build fails */
		{
			g_autofree gchar *good = g_strdup_printf(MID_PROOF, "lo + (hi - lo) / 2");
			g_autofree gchar *bad = g_strdup_printf(MID_PROOF, "(lo + hi) / 2");

			g_assert_true(g_file_set_contents(one, bad, -1, NULL));
			run_in(list[i].path, dir, cache, &r, "check", one, NULL);
			g_assert_cmpint(r.status, ==, 0);
			tlw_run_clear(&r);
			run_in(list[i].path, dir, cache, &r, "check", "--strict", one, NULL);
			g_assert_cmpint(r.status, ==, 1);
			g_assert_nonnull(strstr(r.err, "error[E1704]"));
			if (z3 != NULL || cvc5 != NULL) {
				g_assert_nonnull(strstr(r.err, "no overflow in `+`"));
				tlw_run_clear(&r);
				g_assert_true(g_file_set_contents(one, good, -1, NULL));
				run_in(list[i].path, dir, cache, &r, "check", "--strict", one, NULL);
				if (r.status != 0)
					g_error("a proved contract was refused:\n%s", r.err);
			} else {
				g_assert_nonnull(strstr(r.err, "needs an SMT solver"));
			}
			tlw_run_clear(&r);
		}
	}
}

/*
 * test_overflow:
 *
 * signed overflow (0.40) is a panic with the place and the operands in what
 * `run` compiles, two's complement with --overflow=wrap, and the plain C
 * operator in `render`; suet panics too, and unsigned arithmetic is modulo
 * 2^n everywhere.
 */
static void
test_overflow(
	void
){
	static const struct {
		const gchar *body;
		const gchar *panic;
		const gchar *wrapped;
	} cases[] = {
		{ "var x: i64 = 9223372036854775807; x += n;", "9223372036854775807 + 1", "-9223372036854775808" },
		{ "let a: i64 = -9223372036854775807; let x = a - 1 - n;", "-9223372036854775808 - 1", "9223372036854775807" },
		{ "let a: i64 = 4611686018427387904; let x = a * (n + 1);", "4611686018427387904 * 2", "-9223372036854775808" },
		{ "var x: i32 = 2147483647; x += n as i32;", "2147483647 + 1", "-2147483648" },
		{ "let a: i8 = 127; let x = a + (n as i8);", "127 + 1", "-128" },
		{ "let a: i8 = -128; let x = -a;", "0 - -128", "-128" },
		/* division (0.48): C has no answer for these, with or without wrapping */
		{ "let a: i64 = 10; let x = a / (n - 1);", "division by zero", NULL },
		{ "var x: i32 = 10; x %= (n - 1) as i32;", "division by zero", NULL },
		{ "let a: u8 = 9; let x = a / ((n - 1) as u8);", "division by zero", NULL },
		{ "let a: i32 = -2147483648; let x = a / (-n as i32);", "-2147483648 / -1", "-2147483648" },
		{ "var x: i64 = -9223372036854775808; x /= -n;", "-9223372036854775808 / -1", "-9223372036854775808" },
		{ "let a: i64 = 3; let x = a ** (40 * n);", "3 ** 40", NULL },
	};
	const TlwCompiler *list;
	guint n;
	guint i;
	guint k;

	list = tlw_test_compilers(&n);
	for (i = 0; i < n; i++) {
		g_autofree gchar *dir = NULL;
		g_autofree gchar *src = NULL;
		g_autofree gchar *cache = NULL;
		TlwRun r;

		if (!list[i].render_sub)
			continue;
		dir = tlw_test_tmpdir("cli-overflow");
		src = g_build_filename(dir, "o.tlw", NULL);
		cache = g_strdup_printf("XDG_CACHE_HOME=%s/cache", dir);
		for (k = 0; k < G_N_ELEMENTS(cases); k++) {
			g_autofree gchar *text = g_strdup_printf(
				"fn step(n: i64) {\n\t%s\n\tprint(\"${x}\");\n}\n\nfn main(args: [str]) {\n\tstep(args.len());\n}\n",
				cases[k].body);
			gboolean zero = g_str_has_prefix(cases[k].panic, "division");
			g_autofree gchar *panic = g_strdup_printf("%s%s", zero ? "" : "integer overflow: ", cases[k].panic);
			g_autofree gchar *where = g_strdup_printf("%s (o.tlw:2)", panic);
			const gchar *run[] = { "env", cache, list[i].path, "run", src, NULL };
			const gchar *suet[] = { "env", cache, list[i].path, "run", "--backend=suet", src, NULL };
			const gchar *wrap[] = { "env", cache, list[i].path, "run", "--overflow=wrap", src, NULL };

			g_assert_true(g_file_set_contents(src, text, -1, NULL));
			tlw_test_run(run, NULL, NULL, 120, &r);
			if (r.status == 0 || strstr(r.err, where) == NULL)
				g_error("%s: expected a panic `%s`, got exit %d:\n%s%s", text, where, r.status, r.out, r.err);
			tlw_run_clear(&r);
			tlw_test_run(suet, NULL, NULL, 120, &r);
			if (r.status == 0 || strstr(r.err, panic) == NULL)
				g_error("suet: %s: expected a panic `%s`, got exit %d:\n%s%s", text, panic, r.status, r.out, r.err);
			tlw_run_clear(&r);
			tlw_test_run(wrap, NULL, NULL, 120, &r);
			g_assert_cmpint(r.status == 0, ==, !zero);
			if (cases[k].wrapped != NULL)
				g_assert_cmpstr(g_strchomp(r.out), ==, cases[k].wrapped);
			tlw_run_clear(&r);
		}
		{
			const gchar *render[] = { list[i].path, "render", src, NULL };
			const gchar *trap[] = { list[i].path, "render", "--overflow=trap", src, NULL };
			const gchar *bad[] = { list[i].path, "build", "--overflow=maybe", src, NULL };

			tlw_test_run(render, NULL, NULL, 60, &r);
			g_assert_cmpint(r.status, ==, 0);
			g_assert_null(strstr(r.out, "tlw_trap"));
			tlw_run_clear(&r);
			tlw_test_run(trap, NULL, NULL, 60, &r);
			g_assert_cmpint(r.status, ==, 0);
			g_assert_nonnull(strstr(r.out, "tlw_trap_pow_i64"));
			tlw_run_clear(&r);
			tlw_test_run(bad, NULL, NULL, 60, &r);
			g_assert_cmpint(r.status, ==, 2);
			tlw_run_clear(&r);
		}
		/* unsigned arithmetic stays modulo 2^n */
		{
			const gchar *run[] = { "env", cache, list[i].path, "run", src, NULL };

			g_assert_true(g_file_set_contents(src,
				"fn main(args: [str]) {\n\tlet m: u64 = 18446744073709551615;\n\tlet b: u8 = 255;\n"
				"\tprint(\"${m + (args.len() as u64)} ${b + (args.len() as u8)}\");\n}\n", -1, NULL));
			tlw_test_run(run, NULL, NULL, 120, &r);
			g_assert_cmpstr(r.out, ==, "0 0\n");
			tlw_run_clear(&r);
		}
	}
}

static void
test_run(
	void
){
	const TlwCompiler *list;
	guint n;
	guint i;

	list = tlw_test_compilers(&n);
	for (i = 0; i < n; i++) {
		g_autofree gchar *dir = NULL;
		g_autofree gchar *src = NULL;
		g_autofree gchar *cache = NULL;
		g_autofree gchar *cache_env = NULL;
		g_autofree gchar *runs = NULL;
		const gchar *argv[8];
		TlwRun r;
		GDir *d;
		guint entries;

		if (!list[i].render_sub)
			continue;
		dir = tlw_test_tmpdir("cli-run");
		src = g_build_filename(dir, "script.tlw", NULL);
		cache = g_build_filename(dir, "cache", NULL);
		cache_env = g_strdup_printf("XDG_CACHE_HOME=%s", cache);
		/* a fresh cache: the temporary directory outlives earlier runs */
		argv[0] = "rm";
		argv[1] = "-rf";
		argv[2] = cache;
		argv[3] = NULL;
		tlw_test_run(argv, NULL, NULL, 60, &r);
		tlw_run_clear(&r);
		g_assert_true(g_file_set_contents(src,
			"#!/usr/bin/env -S tallow run\nfn main(args: [str]) -> int {\n\tprint(\"${args.len() - 1} ${args[1]}\");\n\treturn 3;\n}\n",
			-1, NULL));
		argv[0] = "env";
		argv[1] = cache_env;
		argv[2] = list[i].path;
		argv[3] = "run";
		argv[4] = src;
		argv[5] = "one";
		argv[6] = "two";
		argv[7] = NULL;
		tlw_test_run(argv, NULL, NULL, 300, &r);
		g_assert_cmpint(r.status, ==, 3);
		g_assert_cmpstr(r.out, ==, "2 one\n");
		tlw_run_clear(&r);
		/* cached: same output */
		argv[5] = "x";
		argv[6] = NULL;
		tlw_test_run(argv, NULL, NULL, 60, &r);
		g_assert_cmpint(r.status, ==, 3);
		g_assert_cmpstr(r.out, ==, "1 x\n");
		tlw_run_clear(&r);
		runs = g_build_filename(cache, "tallow", "run", NULL);
		d = g_dir_open(runs, 0, NULL);
		g_assert_nonnull(d);
		entries = 0;
		while (g_dir_read_name(d) != NULL)
			entries++;
		g_dir_close(d);
		g_assert_cmpuint(entries, ==, 1);
		/* an edit is a new key */
		g_assert_true(g_file_set_contents(src, "fn main() {\n\tprint(\"edited\");\n}\n", -1, NULL));
		tlw_test_run(argv, NULL, NULL, 300, &r);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_cmpstr(r.out, ==, "edited\n");
		tlw_run_clear(&r);
		/* regression: the program reads the stdin `tallow run` was given */
		g_assert_true(g_file_set_contents(src, "fn main() -> int ! GError {\n\tprint(\"got ${read_stdin()?.trim()}\");\n\treturn 0;\n}\n", -1, NULL));
		tlw_test_run(argv, NULL, "piped text\n", 300, &r);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_cmpstr(r.out, ==, "got piped text\n");
		tlw_run_clear(&r);
		/* regression: a file without main is a clear error, not a linker failure */
		g_assert_true(g_file_set_contents(src, "fn helper() -> i64 = 1;\n", -1, NULL));
		tlw_test_run(argv, NULL, NULL, 60, &r);
		g_assert_cmpint(r.status, ==, 1);
		g_assert_nonnull(strstr(r.err, "has no `fn main()`"));
		g_assert_null(strstr(r.err, "undefined reference"));
		tlw_run_clear(&r);
		/* a violated contract (0.15) aborts with the clause and its place
		 * (run/contract_fail checks the status and stdout) */
		g_assert_true(g_file_set_contents(src, "fn next(n: i64) -> i64\n\tensures result > n\n{\n\treturn n;\n}\n\nfn main() {\n\tprint(\"${next(1)}\");\n}\n", -1, NULL));
		tlw_test_run(argv, NULL, NULL, 300, &r);
		g_assert_cmpint(r.status, !=, 0);
		g_assert_nonnull(strstr(r.err, "tallow: contract violated: ensures result > n (script.tlw:2)"));
		tlw_run_clear(&r);
	}
}

/*
 * test_test:
 *
 * `tallow test DIR` runs the test blocks of every file below DIR: all of
 * them, even after a failure; the status says whether any failed.
 */
static void
test_test(
	void
){
	const TlwCompiler *list;
	guint n;
	guint i;

	list = tlw_test_compilers(&n);
	for (i = 0; i < n; i++) {
		g_autofree gchar *dir = NULL;
		g_autofree gchar *good = NULL;
		g_autofree gchar *bad = NULL;
		g_autofree gchar *cache_env = NULL;
		const gchar *argv[6];
		TlwRun r;

		if (!list[i].render_sub)
			continue;
		dir = tlw_test_tmpdir("cli-test");
		good = g_build_filename(dir, "good.tlw", NULL);
		bad = g_build_filename(dir, "sub", "bad.tlw", NULL);
		cache_env = g_strdup_printf("XDG_CACHE_HOME=%s/cache", dir);
		{
			g_autofree gchar *sub = g_path_get_dirname(bad);

			g_mkdir_with_parents(sub, 0700);
		}
		g_assert_true(g_file_set_contents(good,
			"fn twice(n: i64) -> i64 {\n\treturn n * 2;\n}\n\ntest \"twice\" {\n\tassert(twice(2) == 4);\n}\n", -1, NULL));
		g_assert_true(g_file_set_contents(bad,
			"test \"fails\" {\n\tassert(1 == 2);\n}\n\ntest \"passes\" {\n\tassert(true);\n}\n", -1, NULL));
		argv[0] = "env";
		argv[1] = cache_env;
		argv[2] = list[i].path;
		argv[3] = "test";
		argv[4] = good;
		argv[5] = NULL;
		tlw_test_run(argv, NULL, NULL, 300, &r);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_nonnull(strstr(r.out, "ok 1 /good/twice"));
		tlw_run_clear(&r);
		argv[4] = dir;
		tlw_test_run(argv, NULL, NULL, 300, &r);
		g_assert_cmpint(r.status, !=, 0);
		g_assert_nonnull(strstr(r.out, "not ok 1 /bad/fails"));
		g_assert_nonnull(strstr(r.out, "ok 2 /bad/passes"));
		g_assert_nonnull(strstr(r.out, "ok 1 /good/twice"));
		tlw_run_clear(&r);

		/* property tests (0.15): a passing property, and a failing one shrunk
		 * to its smallest counterexample whatever the seed */
		{
			g_autofree gchar *props = g_build_filename(dir, "props", "props.tlw", NULL);
			g_autofree gchar *pdir = g_path_get_dirname(props);
			const gchar *pargv[7];

			g_mkdir_with_parents(pdir, 0700);
			g_assert_true(g_file_set_contents(props,
				"prop \"double is even\" (n: i32, xs: [i64], s: str, b: bool) {\n\tassert((n as i64) * 2 % 2 == 0);\n\tassert(xs.len() >= 0 && s.len() >= 0 && (b || !b));\n}\n\n"
				"prop \"small\" (n: i64) {\n\tassert(n < 17);\n}\n", -1, NULL));
			pargv[0] = "env";
			pargv[1] = cache_env;
			pargv[2] = "TLW_PROP_SEED=7";
			pargv[3] = list[i].path;
			pargv[4] = "test";
			pargv[5] = props;
			pargv[6] = NULL;
			tlw_test_run(pargv, NULL, NULL, 300, &r);
			g_assert_cmpint(r.status, !=, 0);
			g_assert_nonnull(strstr(r.out, "ok 1 /props/double is even"));
			g_assert_nonnull(strstr(r.out, "not ok 2 /props/small"));
			g_assert_nonnull(strstr(r.out, "property \"small\" falsified after"));
			g_assert_nonnull(strstr(r.out, "(TLW_PROP_SEED=7): n = 17"));
			tlw_run_clear(&r);
		}
	}
}

/*
 * test_unit_algebra:
 *
 * units of measure (0.30): the test blocks of tallowc.units, the pure
 * algebra the checker combines units with (normalized keys, `*`, `/`,
 * powers, how units are shown and mangled), and those of
 * tallowc.measure (0.40), which names say they measure something, and
 * of tallow.crypto (0.40), the long vector of SHA-256.
 */
static void
test_unit_algebra(
	void
){
	const TlwCompiler *list;
	guint n;
	guint i;

	list = tlw_test_compilers(&n);
	for (i = 0; i < n; i++) {
		g_autofree gchar *dir = NULL;
		g_autofree gchar *cache_env = NULL;
		g_autofree gchar *src = NULL;
		g_autofree gchar *measure = NULL;
		g_autofree gchar *crypto = NULL;
		const gchar *argv[8];
		TlwRun r;

		if (!list[i].render_sub)
			continue;
		dir = tlw_test_tmpdir("cli-units");
		cache_env = g_strdup_printf("XDG_CACHE_HOME=%s/cache", dir);
		src = g_build_filename(TLW_TEST_SRCDIR, "src", "compiler", "tallowc", "units.tlw", NULL);
		measure = g_build_filename(TLW_TEST_SRCDIR, "src", "compiler", "tallowc", "measure.tlw", NULL);
		crypto = g_build_filename(TLW_TEST_SRCDIR, "std", "tallow", "crypto.tlw", NULL);
		argv[0] = "env";
		argv[1] = cache_env;
		argv[2] = list[i].path;
		argv[3] = "test";
		argv[4] = src;
		argv[5] = measure;
		argv[6] = crypto;
		argv[7] = NULL;
		tlw_test_run(argv, NULL, NULL, 300, &r);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_nonnull(strstr(r.out, "ok 2 /tallowc/units/multiplication and division"));
		g_assert_nonnull(strstr(r.out, "ok 1 /tallowc/measure/names that end in a unit"));
		g_assert_nonnull(strstr(r.out, "ok 1 /tallow/crypto/FIPS 180-4"));
		g_assert_null(strstr(r.out, "not ok"));
		tlw_run_clear(&r);
	}
}

/* does dir/name exist? */
static gboolean
exists_in(
	const gchar    *dir,
	const gchar    *name
){
	g_autofree gchar *p = g_build_filename(dir, name, NULL);

	return g_file_test(p, G_FILE_TEST_EXISTS);
}

/*
 * test_project:
 *
 * tallow.yaml projects (0.20): `tallow new` scaffolds a program that
 * `tallow build`, `run`, `test`, `check` and `list-packages` handle from
 * the project or a subdirectory, -t picks a target, a missing `uses`
 * package names its Fedora package, a bad manifest is reported with its
 * code, the scaffolded Makefile builds through tallow, and outside any
 * project the commands fail with E0905. A `--lib` scaffold builds a
 * shared library, its header and GIR.
 */
static void
test_project(
	void
){
	const TlwCompiler *list;
	guint n;
	guint i;

	list = tlw_test_compilers(&n);
	for (i = 0; i < n; i++) {
		g_autofree gchar *dir = NULL;
		g_autofree gchar *proj = NULL;
		g_autofree gchar *src = NULL;
		g_autofree gchar *libp = NULL;
		g_autofree gchar *empty = NULL;
		g_autofree gchar *cache_env = NULL;
		g_autofree gchar *exe = NULL;
		g_autofree gchar *yaml = NULL;
		g_autofree gchar *good_yaml = NULL;
		g_autofree gchar *make_tallow = NULL;
		const gchar *t;
		const gchar *argv[4];
		TlwRun r;

		if (!list[i].render_sub)
			continue;
		t = list[i].path;
		dir = tlw_test_tmpdir("cli-project");
		cache_env = g_strdup_printf("XDG_CACHE_HOME=%s/cache", dir);
		proj = g_build_filename(dir, "demo", NULL);
		src = g_build_filename(proj, "src", NULL);
		libp = g_build_filename(dir, "shapes-lib", NULL);
		empty = g_build_filename(dir, "empty", NULL);
		/* the temporary directory outlives earlier runs */
		argv[0] = "rm";
		argv[1] = "-rf";
		argv[2] = proj;
		argv[3] = NULL;
		tlw_test_run(argv, NULL, NULL, 60, &r);
		tlw_run_clear(&r);
		argv[2] = libp;
		tlw_test_run(argv, NULL, NULL, 60, &r);
		tlw_run_clear(&r);
		g_mkdir_with_parents(empty, 0700);

		/* new: the scaffold */
		run_in(t, dir, cache_env, &r, "new", "demo", NULL);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_nonnull(strstr(r.out, "created demo/"));
		tlw_run_clear(&r);
		g_assert_true(exists_in(proj, "tallow.yaml"));
		g_assert_true(exists_in(proj, "src/main.tlw"));
		g_assert_true(exists_in(proj, "src/demo.tlw"));
		g_assert_true(exists_in(proj, "tests/demo_test.tlw"));
		g_assert_true(exists_in(proj, ".gitignore"));
		g_assert_true(exists_in(proj, "Makefile"));
		g_assert_true(exists_in(proj, "config.mk"));
		g_assert_true(exists_in(proj, "rules.mk"));
		run_in(t, dir, cache_env, &r, "new", "demo", NULL);
		g_assert_cmpint(r.status, ==, 1);
		g_assert_nonnull(strstr(r.err, "already exists"));
		tlw_run_clear(&r);
		run_in(t, dir, cache_env, &r, "new", "9lives", NULL);
		g_assert_cmpint(r.status, ==, 2);
		tlw_run_clear(&r);

		/* build: build/demo, which runs */
		run_in(t, proj, cache_env, &r, "build", NULL);
		if (r.status != 0)
			g_error("tallow build of a project failed:\n%s", r.err);
		g_assert_nonnull(strstr(r.out, "built build/demo"));
		tlw_run_clear(&r);
		exe = g_build_filename(proj, "build", "demo", NULL);
		argv[0] = exe;
		argv[1] = "you";
		argv[2] = NULL;
		tlw_test_run(argv, NULL, NULL, 30, &r);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_cmpstr(r.out, ==, "hello, you\n");
		tlw_run_clear(&r);

		/* run, from a subdirectory: `--` and a plain argument */
		run_in(t, src, cache_env, &r, "run", "--", "bob", NULL);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_cmpstr(r.out, ==, "hello, bob\n");
		tlw_run_clear(&r);
		run_in(t, proj, cache_env, &r, "run", "ann", NULL);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_cmpstr(r.out, ==, "hello, ann\n");
		tlw_run_clear(&r);

		/* test, check, list-packages */
		run_in(t, proj, cache_env, &r, "test", NULL);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_nonnull(strstr(r.out, "ok 1 /demo_test/greeting names who"));
		tlw_run_clear(&r);
		run_in(t, proj, cache_env, &r, "check", NULL);
		g_assert_cmpint(r.status, ==, 0);
		tlw_run_clear(&r);
		run_in(t, proj, cache_env, &r, "list-packages", NULL);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_cmpstr(r.out, ==, "gcc\nglib2-devel\npkgconf-pkg-config\n");
		tlw_run_clear(&r);
		run_in(t, proj, cache_env, &r, "build", "-t", "nope", NULL);
		g_assert_cmpint(r.status, ==, 1);
		g_assert_nonnull(strstr(r.err, "no target `nope`"));
		tlw_run_clear(&r);

		/* the scaffolded Makefile goes through tallow too */
		make_tallow = g_strdup_printf("TALLOW=%s", t);
		{
			const gchar *margv[6];

			margv[0] = "env";
			margv[1] = cache_env;
			margv[2] = "make";
			margv[3] = "--no-print-directory";
			margv[4] = make_tallow;
			margv[5] = NULL;
			tlw_test_run(margv, proj, NULL, 300, &r);
			g_assert_cmpint(r.status, ==, 0);
			tlw_run_clear(&r);
		}

		/* a missing `uses` package names its Fedora package; a bad key its code */
		yaml = g_build_filename(proj, "tallow.yaml", NULL);
		g_assert_true(g_file_get_contents(yaml, &good_yaml, NULL, NULL));
		g_assert_true(g_file_set_contents(yaml, "name: demo\nuses: [tallow-no-such-pkg]\n", -1, NULL));
		run_in(t, proj, cache_env, &r, "build", NULL);
		g_assert_cmpint(r.status, ==, 1);
		g_assert_nonnull(strstr(r.err, "pkgconfig(tallow-no-such-pkg)"));
		tlw_run_clear(&r);
		g_assert_true(g_file_set_contents(yaml, "name: demo\nsource: [src]\n", -1, NULL));
		run_in(t, proj, cache_env, &r, "build", NULL);
		g_assert_cmpint(r.status, ==, 1);
		g_assert_nonnull(strstr(r.err, "tallow.yaml:2:1: error[E0903]: unknown key `source`"));
		tlw_run_clear(&r);
		g_assert_true(g_file_set_contents(yaml, good_yaml, -1, NULL));

		/* outside any project: E0905, a usage error */
		run_in(t, empty, cache_env, &r, "build", NULL);
		g_assert_cmpint(r.status, ==, 2);
		g_assert_nonnull(strstr(r.err, "E0905"));
		tlw_run_clear(&r);
		run_in(t, empty, cache_env, &r, "list-packages", NULL);
		g_assert_cmpint(r.status, ==, 2);
		g_assert_nonnull(strstr(r.err, "E0905"));
		tlw_run_clear(&r);

		/* a library: build/libshapes-lib.so, the header and the GIR */
		run_in(t, dir, cache_env, &r, "new", "shapes-lib", "--lib", NULL);
		g_assert_cmpint(r.status, ==, 0);
		tlw_run_clear(&r);
		g_assert_true(exists_in(libp, "src/shapes_lib.tlw"));
		g_assert_false(exists_in(libp, "src/main.tlw"));
		run_in(t, libp, cache_env, &r, "build", NULL);
		if (r.status != 0)
			g_error("tallow build of a library project failed:\n%s", r.err);
		tlw_run_clear(&r);
		g_assert_true(exists_in(libp, "build/libshapes-lib.so"));
		g_assert_true(exists_in(libp, "build/shapes-lib.h"));
		g_assert_true(exists_in(libp, "build/ShapesLib-1.0.gir"));
		run_in(t, libp, cache_env, &r, "test", NULL);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_nonnull(strstr(r.out, "ok 1 /shapes_lib_test/greeting names who"));
		tlw_run_clear(&r);
		run_in(t, libp, cache_env, &r, "list-packages", NULL);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_nonnull(strstr(r.out, "gobject-introspection-devel\n"));
		tlw_run_clear(&r);
		run_in(t, libp, cache_env, &r, "run", NULL);
		g_assert_cmpint(r.status, ==, 1);
		g_assert_nonnull(strstr(r.err, "no program target"));
		tlw_run_clear(&r);
	}
}

/*
 * test_check_caps:
 *
 * `tallow check --caps FILE` (0.18) prints the capabilities the program
 * needs as YAML, per function, with the program's grant; without
 * capabilities declared the report still lists the needs.
 */
static void
test_check_caps(
	void
){
	const TlwCompiler *list;
	guint n;
	guint i;

	list = tlw_test_compilers(&n);
	for (i = 0; i < n; i++) {
		g_autofree gchar *dir = NULL;
		g_autofree gchar *src = NULL;
		const gchar *argv[5];
		TlwRun r;

		if (!list[i].render_sub)
			continue;
		dir = tlw_test_tmpdir("cli-caps");
		src = g_build_filename(dir, "tool.tlw", NULL);
		g_assert_true(g_file_set_contents(src,
			"uses exec, fs(\"/tmp\");\n\nfn list() -> own str ! GError {\n\treturn $(ls /tmp)?;\n}\n\n"
			"fn main() -> int ! GError {\n\tlet s = list()?;\n\tprint(\"${s.len() >= 0}\");\n\treturn 0;\n}\n",
			-1, NULL));
		argv[0] = list[i].path;
		argv[1] = "check";
		argv[2] = "--caps";
		argv[3] = src;
		argv[4] = NULL;
		tlw_test_run(argv, dir, NULL, 60, &r);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_nonnull(strstr(r.out, "sandbox: true\n"));
		g_assert_nonnull(strstr(r.out, "granted:\n  - 'exec'\n  - 'fs(\"/tmp\")'\n"));
		g_assert_nonnull(strstr(r.out, "needs:\n  - 'exec'\nfunctions:\n"));
		g_assert_nonnull(strstr(r.out, "  - name: 'list'\n    module: 'tool'\n    line: 3\n    needs:\n      - 'exec'\n"));
		tlw_run_clear(&r);

		/* no `uses`: no sandbox, but the needs are still listed */
		g_assert_true(g_file_set_contents(src,
			"fn main() {\n\tif $(true) {\n\t\tprint(\"yes\");\n\t}\n}\n", -1, NULL));
		tlw_test_run(argv, dir, NULL, 60, &r);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_nonnull(strstr(r.out, "sandbox: false\ngranted: []\nneeds:\n  - 'exec'\n"));
		tlw_run_clear(&r);

		/* a violation: E1002 on stderr, status 1 */
		g_assert_true(g_file_set_contents(src,
			"uses none;\n\nfn main() {\n\tif $(true) {\n\t\tprint(\"yes\");\n\t}\n}\n", -1, NULL));
		tlw_test_run(argv, dir, NULL, 60, &r);
		g_assert_cmpint(r.status, ==, 1);
		g_assert_nonnull(strstr(r.err, "error[E1002]"));
		tlw_run_clear(&r);

		/* the deferred sandbox (0.24): reported as such; the mode is not a grant */
		g_assert_true(g_file_set_contents(src,
			"uses fs(\"/tmp\"), sandbox(deferred);\n\nfn main() {\n\tsandbox_apply();\n}\n", -1, NULL));
		tlw_test_run(argv, dir, NULL, 60, &r);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_nonnull(strstr(r.out, "sandbox: deferred\ngranted:\n  - 'fs(\"/tmp\")'\nneeds: []\n"));
		tlw_run_clear(&r);
	}
}

/* polls @path until it contains @needle; FALSE after @timeout_s seconds */
static gboolean
wait_for_text(
	const gchar    *path,
	const gchar    *needle,
	guint           timeout_s
){
	gint64 until;

	until = g_get_monotonic_time() + (gint64)timeout_s * G_USEC_PER_SEC;
	while (g_get_monotonic_time() < until) {
		g_autofree gchar *text = NULL;

		if (g_file_get_contents(path, &text, NULL, NULL) && strstr(text, needle) != NULL)
			return TRUE;
		g_usleep(50 * 1000);
	}
	return FALSE;
}

/* the --watch program: reports label() on stderr whenever it changes */
static const gchar *watch_src =
	"import GLib from gir;\n"
	"\n"
	"fn label() -> own str {\n"
	"\treturn \"@LABEL@\";\n"
	"}\n"
	"\n"
	"fn main() {\n"
	"\tlet ctx = GLib.MainContext.default();\n"
	"\tvar last = \"\".dup();\n"
	"\tvar i = 0;\n"
	"\twhile i < 1200 {\n"
	"\t\twhile ctx.iteration(false) {\n"
	"\t\t}\n"
	"\t\tlet l = label();\n"
	"\t\tif l != last {\n"
	"\t\t\tprinterr(\"label ${l}\");\n"
	"\t\t\tlast = l.dup();\n"
	"\t\t}\n"
	"\t\tif l == \"v2\" {\n"
	"\t\t\treturn;\n"
	"\t\t}\n"
	"\t\tGLib.usleep(50000);\n"
	"\t\ti += 1;\n"
	"\t}\n"
	"}\n";

/* the program with label() returning @label */
static gchar *
watch_version(
	const gchar    *label
){
	GString *s;

	s = g_string_new(watch_src);
	g_string_replace(s, "@LABEL@", label, 0);
	return g_string_free(s, FALSE);
}

/*
 * test_run_watch:
 *
 * `tallow run --watch FILE` keeps the program running across edits: a
 * broken edit prints its diagnostics and keeps v1, a good one is swapped
 * in on the program's main loop (it then returns), and tallow-watch waits
 * for the next change until it is terminated. Bounded: every wait has a
 * timeout and the program gives up after a minute.
 */
static void
test_run_watch(
	void
){
	const TlwCompiler *list;
	guint n;
	guint i;

	list = tlw_test_compilers(&n);
	for (i = 0; i < n; i++) {
		g_autoptr(GSubprocessLauncher) launcher = NULL;
		g_autoptr(GSubprocess) proc = NULL;
		g_autoptr(GError) error = NULL;
		g_autofree gchar *dir = NULL;
		g_autofree gchar *src = NULL;
		g_autofree gchar *cache = NULL;
		g_autofree gchar *err_path = NULL;
		g_autofree gchar *out_path = NULL;
		g_autofree gchar *std = NULL;
		g_autofree gchar *v1 = NULL;
		g_autofree gchar *v2 = NULL;
		g_autofree gchar *err_text = NULL;
		gboolean ok;

		if (!list[i].render_sub)
			continue;
		dir = tlw_test_tmpdir("cli-run-watch");
		src = g_build_filename(dir, "app.tlw", NULL);
		cache = g_build_filename(dir, "cache", NULL);
		err_path = g_build_filename(dir, "stderr.txt", NULL);
		out_path = g_build_filename(dir, "stdout.txt", NULL);
		std = g_build_filename(TLW_TEST_SRCDIR, "std", NULL);
		v1 = watch_version("v1");
		v2 = watch_version("v2");
		g_assert_true(g_file_set_contents(src, v1, -1, NULL));
		g_assert_true(g_file_set_contents(err_path, "", -1, NULL));

		launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_NONE);
		g_subprocess_launcher_setenv(launcher, "XDG_CACHE_HOME", cache, TRUE);
		/* the watcher is ended by SIGTERM; its exit is not a leak report */
		g_subprocess_launcher_setenv(launcher, "ASAN_OPTIONS", "detect_leaks=0", TRUE);
		g_subprocess_launcher_set_stdout_file_path(launcher, out_path);
		g_subprocess_launcher_set_stderr_file_path(launcher, err_path);
		proc = g_subprocess_launcher_spawn(launcher, &error, "timeout", "120", list[i].path, "run", "--watch",
			"--std", std, src, NULL);
		g_assert_no_error(error);

		/* v1 runs */
		ok = wait_for_text(err_path, "label v1", 90);
		/* a broken edit: diagnostics, v1 keeps running */
		if (ok) {
			g_assert_true(g_file_set_contents(src, "fn main() {\n\tprint(nope);\n}\n", -1, NULL));
			ok = wait_for_text(err_path, "not reloaded", 60);
		}
		/* v2 is swapped in; the program sees it and returns */
		if (ok) {
			g_assert_true(g_file_set_contents(src, v2, -1, NULL));
			ok = wait_for_text(err_path, "exited with status 0", 60);
		}
		g_subprocess_send_signal(proc, SIGTERM);
		g_subprocess_wait(proc, NULL, NULL);
		g_assert_true(g_file_get_contents(err_path, &err_text, NULL, NULL));
		if (!ok)
			g_error("tallow run --watch did not get through its edits; stderr:\n%s", err_text);
		g_assert_nonnull(strstr(err_text, "label v1\n"));
		g_assert_nonnull(strstr(err_text, "error[E0"));
		g_assert_nonnull(strstr(err_text, "tallow: reloaded "));
		g_assert_nonnull(strstr(err_text, "label v2\n"));
		g_assert_true(strstr(err_text, "label v1\n") < strstr(err_text, "label v2\n"));
		g_assert_true(strstr(err_text, "not reloaded") < strstr(err_text, "label v2\n"));
	}
}

/*
 * The --watch program with a reload state (0.29): v1 counts ticks in
 * State.ticks; v2 renames the field (another layout) and migrates it, and
 * returns once it sees the migrated state.
 */
static const gchar *watch_state_v1 =
	"import GLib from gir;\n"
	"\n"
	"@state\n"
	"struct State {\n"
	"\tticks: i64,\n"
	"}\n"
	"\n"
	"fn state_init() -> own State {\n"
	"\treturn State { ticks = 0 };\n"
	"}\n"
	"\n"
	"fn tick() -> bool {\n"
	"\tlet s = state_get();\n"
	"\ts.ticks += 1;\n"
	"\tif s.ticks == 3 {\n"
	"\t\tprinterr(\"v1 ticking\");\n"
	"\t}\n"
	"\treturn false;\n"
	"}\n"
	"\n"
	"fn main() {\n"
	"\tlet ctx = GLib.MainContext.default();\n"
	"\tvar i = 0;\n"
	"\twhile i < 1200 {\n"
	"\t\twhile ctx.iteration(false) {\n"
	"\t\t}\n"
	"\t\tif tick() {\n"
	"\t\t\treturn;\n"
	"\t\t}\n"
	"\t\tGLib.usleep(50000);\n"
	"\t\ti += 1;\n"
	"\t}\n"
	"}\n";

static const gchar *watch_state_v2 =
	"import GLib from gir;\n"
	"\n"
	"@state\n"
	"struct State {\n"
	"\tcount: i64,\n"
	"\tseen: bool,\n"
	"}\n"
	"\n"
	"struct StateV1 {\n"
	"\tticks: i64,\n"
	"}\n"
	"\n"
	"@migrate\n"
	"pure fn migrate(old: own StateV1) -> own State {\n"
	"\treturn State { count = old.ticks, seen = false };\n"
	"}\n"
	"\n"
	"fn state_init() -> own State {\n"
	"\treturn State { count = 0, seen = false };\n"
	"}\n"
	"\n"
	"fn tick() -> bool {\n"
	"\tlet s = state_get();\n"
	"\tif s.count >= 3 {\n"
	"\t\tprinterr(\"v2 carried ${s.count >= 3}\");\n"
	"\t\treturn true;\n"
	"\t}\n"
	"\tprinterr(\"v2 lost the count\");\n"
	"\treturn true;\n"
	"}\n"
	"\n"
	"fn main() {\n"
	"\tprinterr(\"v2 main\");\n"
	"}\n";

/*
 * test_run_watch_migrate:
 *
 * `tallow run --watch` with a @state struct (0.29): an edit that changes
 * its layout runs the @migrate function, reports it, and the new code
 * sees the state the old code built.
 */
static void
test_run_watch_migrate(
	void
){
	const TlwCompiler *list;
	guint n;
	guint i;

	list = tlw_test_compilers(&n);
	for (i = 0; i < n; i++) {
		g_autoptr(GSubprocessLauncher) launcher = NULL;
		g_autoptr(GSubprocess) proc = NULL;
		g_autoptr(GError) error = NULL;
		g_autofree gchar *dir = NULL;
		g_autofree gchar *src = NULL;
		g_autofree gchar *cache = NULL;
		g_autofree gchar *err_path = NULL;
		g_autofree gchar *out_path = NULL;
		g_autofree gchar *std = NULL;
		g_autofree gchar *err_text = NULL;
		gboolean ok;

		if (!list[i].render_sub)
			continue;
		dir = tlw_test_tmpdir("cli-run-watch-migrate");
		src = g_build_filename(dir, "app.tlw", NULL);
		cache = g_build_filename(dir, "cache", NULL);
		err_path = g_build_filename(dir, "stderr.txt", NULL);
		out_path = g_build_filename(dir, "stdout.txt", NULL);
		std = g_build_filename(TLW_TEST_SRCDIR, "std", NULL);
		g_assert_true(g_file_set_contents(src, watch_state_v1, -1, NULL));
		g_assert_true(g_file_set_contents(err_path, "", -1, NULL));

		launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_NONE);
		g_subprocess_launcher_setenv(launcher, "XDG_CACHE_HOME", cache, TRUE);
		g_subprocess_launcher_setenv(launcher, "ASAN_OPTIONS", "detect_leaks=0", TRUE);
		g_subprocess_launcher_set_stdout_file_path(launcher, out_path);
		g_subprocess_launcher_set_stderr_file_path(launcher, err_path);
		proc = g_subprocess_launcher_spawn(launcher, &error, "timeout", "120", list[i].path, "run", "--watch",
			"--std", std, src, NULL);
		g_assert_no_error(error);

		ok = wait_for_text(err_path, "v1 ticking", 90);
		if (ok) {
			g_assert_true(g_file_set_contents(src, watch_state_v2, -1, NULL));
			ok = wait_for_text(err_path, "exited with status 0", 60);
		}
		g_subprocess_send_signal(proc, SIGTERM);
		g_subprocess_wait(proc, NULL, NULL);
		g_assert_true(g_file_get_contents(err_path, &err_text, NULL, NULL));
		if (!ok)
			g_error("tallow run --watch did not migrate its state; stderr:\n%s", err_text);
		g_assert_nonnull(strstr(err_text, "tallow: migrated the state of "));
		g_assert_nonnull(strstr(err_text, " with migrate\n"));
		g_assert_nonnull(strstr(err_text, "v2 carried true\n"));
		g_assert_null(strstr(err_text, "v2 lost the count"));
	}
}

/*
 * test_fuzz:
 *
 * tallow fuzz (0.31) where a golden cannot hold the output: an input that
 * crashes the harness or hangs it past --timeout is a failure of that
 * input, shrunk like any other (and the driver survives); -f naming no
 * function is E1201, a file without contracts E1202; --c-include, --pkg,
 * --cflags and --libs build a harness for code with C dependencies and
 * appear in reproduce: (0.32.3); a project fuzzes its sources; --unproven; and the pure generator core's own test blocks
 * (std/tallow/fuzz.tlw) pass under `tallow test`.
 */
static void
test_fuzz(
	void
){
	const TlwCompiler *list;
	guint n;
	guint i;

	list = tlw_test_compilers(&n);
	for (i = 0; i < n; i++) {
		g_autofree gchar *dir = NULL;
		g_autofree gchar *cache_env = NULL;
		g_autofree gchar *crash = NULL;
		g_autofree gchar *plain = NULL;
		g_autofree gchar *proj = NULL;
		g_autofree gchar *core = NULL;
		const gchar *t;
		TlwRun r;

		if (!list[i].render_sub)
			continue;
		t = list[i].path;
		dir = tlw_test_tmpdir("cli-fuzz");
		cache_env = g_strdup_printf("XDG_CACHE_HOME=%s/cache", dir);
		crash = g_build_filename(dir, "crash.tlw", NULL);
		plain = g_build_filename(dir, "plain.tlw", NULL);
		g_assert_true(g_file_set_contents(crash,
			"extern include \"unistd.h\";\n\n"
			"fn nap() = inline c () {\n\tsleep(30);\n}\n\n"
			"fn segv() = inline c () {\n\tvolatile int *p = NULL;\n\n\t*p = 1;\n}\n\n"
			"/* hangs above 3 */\nfn slow(n: i64) -> i64\n\trequires n >= 0 && n <= 6\n\tensures result >= 0\n{\n\tif n > 3 {\n\t\tnap();\n\t}\n\treturn n;\n}\n\n"
			"/* dies on negatives */\nfn deref(n: i64) -> i64\n\tensures result >= 0\n{\n\tif n < 0 {\n\t\tsegv();\n\t}\n\treturn n;\n}\n\n"
			"fn main() {\n}\n", -1, NULL));
		g_assert_true(g_file_set_contents(plain,
			"fn twice(n: i64) -> i64 {\n\treturn n * 2;\n}\n\nfn main() {\n\tprint(\"${twice(2)}\");\n}\n", -1, NULL));

		/* a crash and a hang, each pinned to its input and shrunk */
		run_in(t, dir, cache_env, &r, "fuzz", "--seed", "1", "--timeout", "1", "crash.tlw", NULL);
		g_assert_cmpint(r.status, ==, 1);
		g_assert_nonnull(strstr(r.out, "slow: FAILED"));
		g_assert_nonnull(strstr(r.out, "timed out (more than 1 s)"));
		g_assert_nonnull(strstr(r.out, "counterexample (shrunk in"));
		g_assert_nonnull(strstr(r.out, "slow(4)"));
		g_assert_nonnull(strstr(r.out, "deref: FAILED"));
		g_assert_nonnull(strstr(r.out, "deref(-1)"));
		g_assert_nonnull(strstr(r.out, "reproduce: tallow fuzz crash.tlw -f deref --seed 1 --timeout 1"));
		g_assert_nonnull(strstr(r.out, "fuzz: 2 functions, 0 passed, 2 failed, 0 skipped"));
		tlw_run_clear(&r);

		/* TAP */
		run_in(t, dir, cache_env, &r, "fuzz", "--tap", "--seed", "1", "-f", "deref", "crash.tlw", NULL);
		g_assert_cmpint(r.status, ==, 1);
		g_assert_true(g_str_has_prefix(r.out, "TAP version 13\n1..1\nnot ok 1 - deref\n"));
		g_assert_nonnull(strstr(r.out, "# counterexample: deref(-1)"));
		tlw_run_clear(&r);

		/* E1201: -f names no function; E1202: nothing has a contract */
		run_in(t, dir, cache_env, &r, "fuzz", "-f", "nope", "crash.tlw", NULL);
		g_assert_cmpint(r.status, ==, 1);
		g_assert_nonnull(strstr(r.err, "error[E1201]"));
		tlw_run_clear(&r);
		run_in(t, dir, cache_env, &r, "fuzz", "plain.tlw", NULL);
		g_assert_cmpint(r.status, ==, 1);
		g_assert_nonnull(strstr(r.err, "error[E1202]"));
		tlw_run_clear(&r);
		/* a function without a contract, named: still fuzzed (crash-only) */
		run_in(t, dir, cache_env, &r, "fuzz", "--seed", "3", "-f", "twice", "plain.tlw", NULL);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_nonnull(strstr(r.out, "twice: ok, 100 runs"));
		tlw_run_clear(&r);
		run_in(t, dir, cache_env, &r, "fuzz", "--runs", "0", "plain.tlw", NULL);
		g_assert_cmpint(r.status, ==, 2);
		tlw_run_clear(&r);

		/* C dependencies (0.32.3): a harness for code calling C needs the
		 * header's directory, the C source or library and its flags;
		 * reproduce: repeats them */
		{
			g_autofree gchar *csrc = g_build_filename(dir, "csrc", NULL);
			g_autofree gchar *h = g_build_filename(csrc, "twice.h", NULL);
			g_autofree gchar *cf = g_build_filename(csrc, "twice.c", NULL);
			g_autofree gchar *wrap = g_build_filename(dir, "wrap.tlw", NULL);

			g_assert_cmpint(g_mkdir_with_parents(csrc, 0755), ==, 0);
			g_assert_true(g_file_set_contents(h, "long c_twice(long n);\n", -1, NULL));
			g_assert_true(g_file_set_contents(cf,
				"long c_twice(long n) { return n == 7 ? 0 : n * TWICE_FACTOR; }\n", -1, NULL));
			g_assert_true(g_file_set_contents(wrap,
				"extern include \"twice.h\";\nextern fn c_twice(n: i64) -> i64 = \"c_twice\";\n\n"
				"fn twice(n: i64) -> i64\n\trequires n >= 0 && n <= 20\n\tensures result == n * 2\n{\n\treturn c_twice(n);\n}\n\n"
				"fn main() {\n}\n", -1, NULL));
			run_in(t, dir, cache_env, &r, "fuzz", "--seed", "1", "wrap.tlw", NULL);
			g_assert_cmpint(r.status, ==, 1);
			g_assert_nonnull(strstr(r.err, "the fuzz harness of wrap.tlw did not build"));
			tlw_run_clear(&r);
			run_in(t, dir, cache_env, &r, "fuzz", "--seed", "1", "--c-include", "csrc", "--cflags", "-DTWICE_FACTOR=2",
				"--libs", "csrc/twice.c", "--pkg", "glib-2.0", "wrap.tlw", NULL);
			if (r.status != 1)
				g_test_message("%s%s", r.out, r.err);
			g_assert_cmpint(r.status, ==, 1);
			g_assert_nonnull(strstr(r.out, "counterexample (shrunk in 0 steps): twice(7)"));
			g_assert_nonnull(strstr(r.out, "reproduce: tallow fuzz wrap.tlw -f twice --seed 1 --c-include 'csrc' --pkg 'glib-2.0' "
				"--cflags '-DTWICE_FACTOR=2' --libs 'csrc/twice.c'"));
			tlw_run_clear(&r);
			/* a missing package is named, with its Fedora package */
			run_in(t, dir, cache_env, &r, "fuzz", "--pkg", "tallow-no-such-pkg", "wrap.tlw", NULL);
			g_assert_cmpint(r.status, ==, 1);
			g_assert_nonnull(strstr(r.err, "pkg-config package `tallow-no-such-pkg` (tallow.yaml `uses` or --pkg) is not installed"));
			tlw_run_clear(&r);
			/* the same options on build */
			run_in(t, dir, cache_env, &r, "build", "--c-include", "csrc", "--cflags", "-DTWICE_FACTOR=2",
				"--libs", "csrc/twice.c", "-o", "wrap", "wrap.tlw", NULL);
			g_assert_cmpint(r.status, ==, 0);
			tlw_run_clear(&r);
		}

		/* --unproven: deref is proved by no solver (it calls a C function) */
		run_in(t, dir, cache_env, &r, "fuzz", "--unproven", "--seed", "1", "-f", "deref", "crash.tlw", NULL);
		g_assert_cmpint(r.status, ==, 1);
		g_assert_nonnull(strstr(r.out, "deref: FAILED"));
		tlw_run_clear(&r);

		/* a project: every source with a contract */
		proj = g_build_filename(dir, "proj", NULL);
		if (!g_file_test(proj, G_FILE_TEST_IS_DIR)) {
			run_in(t, dir, cache_env, &r, "new", "proj", NULL);
			g_assert_cmpint(r.status, ==, 0);
			tlw_run_clear(&r);
			{
				g_autofree gchar *mod = g_build_filename(proj, "src", "proj.tlw", NULL);
				g_autofree gchar *text = tlw_test_read(mod);
				g_autofree gchar *more = g_strconcat(text,
					"\nfn halve(n: i64) -> i64\n\trequires n >= 0 && n <= 1000\n\tensures result * 2 <= n\n{\n\treturn n / 2;\n}\n", NULL);

				g_assert_true(g_file_set_contents(mod, more, -1, NULL));
			}
		}
		run_in(t, proj, cache_env, &r, "fuzz", "--seed", "5", NULL);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_nonnull(strstr(r.out, "halve: ok, 100 runs (requires-guided: n in [0, 1000])"));
		tlw_run_clear(&r);

		/* the pure core's test blocks */
		core = g_build_filename(TLW_TEST_SRCDIR, "std", "tallow", "fuzz.tlw", NULL);
		run_in(t, dir, cache_env, &r, "test", core, NULL);
		if (r.status != 0)
			g_test_message("%s%s", r.out, r.err);
		g_assert_cmpint(r.status, ==, 0);
		g_assert_nonnull(strstr(r.out, "encode and the harness readers agree"));
		tlw_run_clear(&r);
	}
}

/* the response line of `out` with this id and kind (the test fails without one) */
static gchar *
repl_line(
	const gchar    *out,
	const gchar    *id,
	const gchar    *kind
){
	g_auto(GStrv) lines = NULL;
	g_autofree gchar *want_id = NULL;
	g_autofree gchar *want_kind = NULL;
	guint i;

	want_id = g_strdup_printf("{\"id\":%s,", id);
	want_kind = g_strdup_printf("\"kind\":\"%s\"", kind);
	lines = g_strsplit(out, "\n", -1);
	for (i = 0; lines[i] != NULL; i++) {
		if (g_str_has_prefix(lines[i], want_id) && strstr(lines[i], want_kind) != NULL)
			return g_strdup(lines[i]);
	}
	g_error("no %s response to request %s in:\n%s", kind, id, out);
	return NULL;
}

/* the 0-based position of the response for id/kind among the lines of out */
static gint
repl_index(
	const gchar    *out,
	const gchar    *id,
	const gchar    *kind
){
	g_auto(GStrv) lines = NULL;
	g_autofree gchar *want_id = NULL;
	g_autofree gchar *want_kind = NULL;
	guint i;

	want_id = g_strdup_printf("{\"id\":%s,", id);
	want_kind = g_strdup_printf("\"kind\":\"%s\"", kind);
	lines = g_strsplit(out, "\n", -1);
	for (i = 0; lines[i] != NULL; i++) {
		if (g_str_has_prefix(lines[i], want_id) && strstr(lines[i], want_kind) != NULL)
			return (gint)i;
	}
	return -1;
}

/*
 * test_repl_json:
 *
 * `tallow repl --json` (and `tallow-suet repl --json`): a ready line, then
 * one response per request line, by id; program output arrives as output
 * responses before the value; diagnostics carry their code and their span
 * in the input; panics and limits are errors and the session goes on.
 */
static void
test_repl_json(
	void
){
	const gchar *requests =
		"{\"id\":1,\"op\":\"eval\",\"code\":\"let words = \\\"the cat and the hat\\\".split(\\\" \\\")\"}\n"
		"{\"id\":2,\"op\":\"eval\",\"code\":\"words.len()\"}\n"
		"{\"id\":3,\"op\":\"eval\",\"code\":\"fn shout(s: str) -> own str {\"}\n"
		"{\"id\":4,\"op\":\"eval\",\"code\":\"fn shout(s: str) -> own str {\\n\\treturn s.upper();\\n}\"}\n"
		"{\"id\":5,\"op\":\"eval\",\"code\":\"shout(words[1])\"}\n"
		"{\"id\":6,\"op\":\"eval\",\"code\":\"\\n  words.len() + \\\"a\\\"\"}\n"
		"{\"id\":7,\"op\":\"eval\",\"code\":\"panic(\\\"boom\\\")\"}\n"
		"{\"id\":8,\"op\":\"eval\",\"code\":\"while true { }\"}\n"
		"{\"id\":9,\"op\":\"eval\",\"code\":\"print(\\\"side\\\"); printerr(\\\"warn\\\")\"}\n"
		"{\"id\":10,\"op\":\"eval\",\"code\":\"fn seven() -> i64 { print(\\\"side\\\"); return 7; }\"}\n"
		"{\"id\":11,\"op\":\"eval\",\"code\":\"seven() * 6\"}\n"
		"{\"id\":12,\"op\":\"complete\",\"prefix\":\"wo\"}\n"
		"{\"id\":13,\"op\":\"complete\",\"prefix\":\"words.le\"}\n"
		"{\"id\":14,\"op\":\"type\",\"code\":\"words\"}\n"
		"{\"id\":15,\"op\":\"items\"}\n"
		"not json\n"
		"{\"id\":\"s\",\"op\":\"frobnicate\"}\n"
		"{\"id\":16,\"op\":\"reset\"}\n"
		"{\"id\":17,\"op\":\"eval\",\"code\":\"words\"}\n"
		"{\"id\":18,\"op\":\"eval\",\"code\":\"exit(4)\"}\n"
		"{\"id\":19,\"op\":\"eval\",\"code\":\"1\"}\n";
	g_autofree gchar *std = NULL;
	g_autofree gchar *suet = NULL;
	g_autofree gchar *dir = NULL;
	const gchar *tallow;
	const gchar *argv[8];
	guint pass;

	tallow = g_getenv("TLW_TALLOW");
	if (tallow == NULL)
		tallow = "build/release/tallow";
	dir = g_path_get_dirname(tallow);
	suet = g_build_filename(dir, "tallow-suet", NULL);
	if (!g_file_test(suet, G_FILE_TEST_IS_EXECUTABLE)) {
		g_test_skip("tallow-suet was not built (libffi-devel)");
		return;
	}
	std = g_build_filename(TLW_TEST_SRCDIR, "std", NULL);
	for (pass = 0; pass < 2; pass++) {
		gchar *m;
		TlwRun r;

		/* `tallow repl --json` hands over to `tallow-suet repl --json` */
		argv[0] = pass == 0 ? tallow : suet;
		argv[1] = "repl";
		argv[2] = "--json";
		argv[3] = "--std";
		argv[4] = std;
		argv[5] = "--max-steps";
		argv[6] = "100000";
		argv[7] = NULL;
		tlw_test_run(argv, NULL, requests, 120, &r);
		/* exit(4) ends the session with its status; request 19 is not read */
		g_assert_cmpint(r.status, ==, 4);
		g_assert_true(g_str_has_prefix(r.out, "{\"kind\":\"ready\",\"version\":\""));
		g_assert_cmpstr(r.err, ==, "");

		m = repl_line(r.out, "1", "value");
		g_assert_cmpstr(m, ==, "{\"id\":1,\"kind\":\"value\",\"value\":\"\",\"type\":\"()\"}");
		g_free(m);
		m = repl_line(r.out, "2", "value");
		g_assert_cmpstr(m, ==, "{\"id\":2,\"kind\":\"value\",\"value\":\"5\",\"type\":\"i64\"}");
		g_free(m);
		m = repl_line(r.out, "3", "incomplete");
		g_assert_cmpstr(m, ==, "{\"id\":3,\"kind\":\"incomplete\"}");
		g_free(m);
		g_free(repl_line(r.out, "4", "value"));
		m = repl_line(r.out, "5", "value");
		g_assert_cmpstr(m, ==, "{\"id\":5,\"kind\":\"value\",\"value\":\"CAT\",\"type\":\"str\"}");
		g_free(m);
		/* the span is in the code as sent: line 2, after its indentation */
		m = repl_line(r.out, "6", "error");
		g_assert_nonnull(strstr(m, "\"code\":\"E0405\""));
		g_assert_nonnull(strstr(m, "\"span\":{\"line\":2,\"col\":15,\"end_line\":2,\"end_col\":16}"));
		g_free(m);
		m = repl_line(r.out, "7", "error");
		g_assert_nonnull(strstr(m, "\"code\":\"panic\""));
		g_assert_nonnull(strstr(m, "boom"));
		g_free(m);
		/* regression: --max-steps holds in the REPL (it ran forever) */
		m = repl_line(r.out, "8", "error");
		g_assert_nonnull(strstr(m, "\"code\":\"limit\""));
		g_free(m);
		/* output of a statement, then its (unit) value */
		m = repl_line(r.out, "9", "output");
		g_assert_nonnull(strstr(m, "\"stream\":\"stdout\",\"text\":\"side\\n\""));
		g_free(m);
		m = repl_line(r.out, "9", "output\",\"stream\":\"stderr");
		g_assert_nonnull(strstr(m, "\"text\":\"warn\\n\""));
		g_free(m);
		/* an expression's own output comes before its value */
		m = repl_line(r.out, "11", "output");
		g_assert_nonnull(strstr(m, "\"text\":\"side\\n\""));
		g_free(m);
		m = repl_line(r.out, "11", "value");
		g_assert_cmpstr(m, ==, "{\"id\":11,\"kind\":\"value\",\"value\":\"42\",\"type\":\"i64\"}");
		g_free(m);
		g_assert_cmpint(repl_index(r.out, "11", "output"), <, repl_index(r.out, "11", "value"));
		m = repl_line(r.out, "12", "candidates");
		g_assert_nonnull(strstr(m, "{\"label\":\"words\",\"kind\":\"variable\",\"detail\":\"let words: own [str]\"}"));
		g_assert_null(strstr(m, "\"label\":\"shout\""));
		g_free(m);
		m = repl_line(r.out, "13", "candidates");
		g_assert_nonnull(strstr(m, "{\"label\":\"len\",\"kind\":\"method\""));
		g_free(m);
		m = repl_line(r.out, "14", "type");
		g_assert_cmpstr(m, ==, "{\"id\":14,\"kind\":\"type\",\"type\":\"[str]\"}");
		g_free(m);
		m = repl_line(r.out, "15", "items");
		g_assert_nonnull(strstr(m, "\"items\":[\"fn shout(s: str) -> own str {"));
		g_assert_nonnull(strstr(m, "fn seven()"));
		g_free(m);
		m = repl_line(r.out, "null", "error");
		g_assert_nonnull(strstr(m, "\"code\":\"bad-request\""));
		g_free(m);
		m = repl_line(r.out, "\"s\"", "error");
		g_assert_nonnull(strstr(m, "\"code\":\"bad-request\""));
		g_free(m);
		g_free(repl_line(r.out, "16", "ok"));
		/* reset forgot the bindings */
		m = repl_line(r.out, "17", "error");
		g_assert_nonnull(strstr(m, "\"code\":\"E0301\""));
		g_free(m);
		m = repl_line(r.out, "18", "exit");
		g_assert_cmpstr(m, ==, "{\"id\":18,\"kind\":\"exit\",\"code\":4}");
		g_free(m);
		g_assert_cmpint(repl_index(r.out, "19", "value"), ==, -1);
		tlw_run_clear(&r);
	}
	/* --json belongs to repl */
	argv[0] = suet;
	argv[1] = "run";
	argv[2] = "--json";
	argv[3] = "x.tlw";
	argv[4] = NULL;
	{
		TlwRun r;

		tlw_test_run(argv, NULL, NULL, 60, &r);
		g_assert_cmpint(r.status, ==, 2);
		g_assert_nonnull(strstr(r.err, "--json is an option of `repl`"));
		tlw_run_clear(&r);
	}
}

int
main(
	int     argc,
	char  **argv
){
	const TlwCompiler *list;
	guint n;
	guint i;

	g_test_init(&argc, &argv, NULL);
	list = tlw_test_compilers(&n);
	for (i = 0; i < n; i++) {
		g_autofree gchar *p1 = g_strdup_printf("/cli/%s/info", list[i].name);
		g_autofree gchar *p2 = g_strdup_printf("/cli/%s/usage", list[i].name);

		g_test_add_data_func(p1, &list[i], test_info_flags);
		g_test_add_data_func(p2, &list[i], test_usage_errors);
	}
	g_test_add_func("/cli/tallow/explain-code", test_explain_code);
	g_test_add_func("/cli/tallow/build", test_build);
	g_test_add_func("/cli/tallow/imported-modules-link-twice", test_imported_modules_link_twice);
	g_test_add_func("/cli/tallow/export-imports", test_export_imports);
	g_test_add_func("/cli/tallow/build-gir", test_build_gir);
	g_test_add_func("/cli/tallow/gir-units", test_gir_units);
	g_test_add_func("/cli/tallow/run", test_run);
	g_test_add_func("/cli/tallow/run-watch", test_run_watch);
	g_test_add_func("/cli/tallow/run-watch-migrate", test_run_watch_migrate);
	g_test_add_func("/cli/tallow/test", test_test);
	g_test_add_func("/cli/tallow/unit-algebra", test_unit_algebra);
	g_test_add_func("/cli/tallow/check-caps", test_check_caps);
	g_test_add_func("/cli/tallow/project", test_project);
	g_test_add_func("/cli/tallow/fuzz", test_fuzz);
	g_test_add_func("/cli/tallow/repl-json", test_repl_json);
	g_test_add_func("/cli/tallow/overflow", test_overflow);
	g_test_add_func("/cli/tallow/strict", test_strict);
	return g_test_run();
}
