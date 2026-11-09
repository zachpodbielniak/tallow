/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * test-check.c - tallow0 name resolution, typing, ownership modes,
 * exhaustiveness and diagnostics, driven in-process through the same
 * API the tallow0 binary uses; plus emission checks on the result.
 */

#include "tlw0-check.h"
#include "tlw0-emit.h"
#include "tlw-test.h"

#include <string.h>

typedef struct
{
	Tlw0Arena   *arena;
	Tlw0Diag     diag;
	Tlw0Program *prog;
	gboolean     ok;
	gchar       *dir;
} Fx;

/* write @files (name, text, name, text, ..., NULL) and check the first */
static void
check_files(
	Fx             *fx,
	const gchar    *tag,
	...
){
	va_list ap;
	const gchar *name;
	g_autofree gchar *root = NULL;
	g_autofree gchar *std = NULL;

	fx->dir = tlw_test_tmpdir(tag);
	va_start(ap, tag);
	while ((name = va_arg(ap, const gchar *)) != NULL) {
		const gchar *text;
		g_autofree gchar *path = NULL;
		g_autofree gchar *parent = NULL;

		text = va_arg(ap, const gchar *);
		path = g_build_filename(fx->dir, name, NULL);
		parent = g_path_get_dirname(path);
		g_mkdir_with_parents(parent, 0755);
		g_assert_true(g_file_set_contents_full(path, text, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0644, NULL));
		if (root == NULL)
			root = g_strdup(path);
	}
	va_end(ap);
	fx->arena = tlw0_arena_new();
	tlw0_diag_init(&fx->diag);
	fx->prog = tlw0_program_new(fx->arena, &fx->diag);
	std = g_build_filename(TLW_TEST_SRCDIR, "std", NULL);
	tlw0_program_add_search_dir(fx->prog, std);
	fx->ok = tlw0_program_load(fx->prog, root, TRUE) && tlw0_program_check(fx->prog);
}

static void
check(
	Fx             *fx,
	const gchar    *tag,
	const gchar    *src
){
	check_files(fx, tag, "main.tlw", src, NULL);
}

static void
done(
	Fx *fx
){
	tlw0_program_free(fx->prog);
	tlw0_diag_clear(&fx->diag);
	tlw0_arena_free(fx->arena);
	g_free(fx->dir);
}

static void
expect_error(
	const gchar    *tag,
	const gchar    *src,
	const gchar    *code
){
	Fx fx;

	check(&fx, tag, src);
	if (fx.ok || strstr(fx.diag.out->str, code) == NULL)
		g_error("%s: expected %s, got:\n%s", tag, code, fx.diag.out->str);
	done(&fx);
}

static void
expect_ok(
	const gchar    *tag,
	const gchar    *src
){
	Fx fx;

	check(&fx, tag, src);
	if (!fx.ok)
		g_error("%s: unexpected errors:\n%s", tag, fx.diag.out->str);
	done(&fx);
}

static void
test_names(
	void
){
	/* regression: a function named like a generated helper (struct Loc -> loc_new) */
	expect_ok("names-helper-collision", "struct Loc { a: i64 }\nfn loc_new(a: i64) -> own Loc { return Loc { a = a }; }\n"
		"fn main() { let l = loc_new(1); print(\"${l.a}\"); }");
	expect_ok("names-ok", "fn f(a: i64) -> i64 { let b = a; return b; }\nfn main() { print(\"${f(1)}\"); }");
	expect_error("names-unknown", "fn main() { print(nope); }", "E0301");
	expect_error("names-unknown-fn", "fn main() { nope(); }", "E0301");
	expect_error("names-unknown-type", "fn f(x: Nope) { }", "E0302");
	expect_error("names-dup", "fn f() { }\nfn f() { }", "E0304");
	expect_error("names-local-call", "fn main() { let x = 1; x(); }", "E0403");
	expect_error("names-method", "fn main() { let x = 1; x.frob(); }", "E0308");
	expect_error("names-field", "struct P { a: i64 }\nfn main() { let p = P { a = 1 }; print(\"${p.b}\"); }", "E0307");
}

static void
test_modules(
	void
){
	Fx fx;

	check_files(&fx, "modules",
		"main.tlw", "import util.text;\nimport util.math as M;\nfn main() { print(shout(\"x\")); print(\"${M.sq(3)}\"); }\n",
		"util/text.tlw", "module util.text;\nfn shout(s: str) -> own str { return s.upper(); }\n",
		"util/math.tlw", "module util.math;\nfn sq(n: i64) -> i64 { return n * n; }\n",
		NULL);
	if (!fx.ok)
		g_error("%s", fx.diag.out->str);
	g_assert_cmpuint(fx.prog->modules->len, ==, 4);
	done(&fx);

	check_files(&fx, "modules-missing", "main.tlw", "import no.such;\nfn main() { }\n", NULL);
	g_assert_false(fx.ok);
	g_assert_nonnull(strstr(fx.diag.out->str, "E0303"));
	done(&fx);

	check_files(&fx, "modules-mismatch",
		"main.tlw", "import a.b;\nfn main() { }\n",
		"a/b.tlw", "module a.c;\n", NULL);
	g_assert_nonnull(strstr(fx.diag.out->str, "E0309"));
	done(&fx);

	check_files(&fx, "modules-ambiguous",
		"main.tlw", "import p;\nimport q;\nfn main() { print(dup2()); }\n",
		"p.tlw", "module p;\nfn dup2() -> str { return \"p\"; }\n",
		"q.tlw", "module q;\nfn dup2() -> str { return \"q\"; }\n", NULL);
	g_assert_nonnull(strstr(fx.diag.out->str, "E0305"));
	done(&fx);
}

static void
test_types(
	void
){
	expect_error("types-arg", "fn f(n: i64) { }\nfn main() { f(\"x\"); }", "E0401");
	expect_error("types-argc", "fn f(n: i64) { }\nfn main() { f(1, 2); }", "E0402");
	expect_error("types-ops", "fn main() { let x = \"a\" + \"b\"; }", "E0405");
	expect_error("types-cond", "fn main() { if 1 { } }", "E0401");
	expect_error("types-cast", "fn main() { let s = \"x\" as i64; }", "E0414");
	expect_error("types-infer", "fn main() { let xs = []; }", "E0406");
	expect_error("types-none", "fn main() { let x = none; }", "E0406");
	expect_error("types-unit", "fn g() { }\nfn main() { let x = g(); }", "E0419");
	expect_error("types-index", "fn main() { let n = 1; let x = n[0]; }", "E0404");
	expect_error("types-map-key", "fn main() { let m: {f64: i64} = {}; }", "E0401");
	expect_error("types-interp", "type C = A | B;\nfn main() { let c = A; print(\"${c}\"); }", "E0410");
	expect_error("types-null-interp", "fn main() { let n = \"1\".parse_i64(); print(\"${n}\"); }", "E0410");
	expect_error("types-literal-range", "fn main() { let b: u8 = 300; }", "E0401");
	expect_ok("types-literals", "fn main() { let a: u8 = 255; let b: f64 = 1; let c: ?i64 = 3; let d = c ?? 0; print(\"${a}${b}${d}\"); }");
	expect_ok("types-none-cmp", "fn main() { let n = \"1\".parse_i64(); if n == none { print(\"none\"); } }");
}

static void
test_ownership(
	void
){
	expect_error("own-field", "struct S { n: own str }\nfn f(x: str) -> own S { return S { n = x }; }", "E0601");
	expect_error("own-return-borrow", "fn f() -> str { return \"${1}\"; }", "E0602");
	expect_error("own-return-local", "fn f() -> str { let s = \"${1}\"; return s; }", "E0602");
	expect_error("own-temp-var", "fn main() { var s = \"a\"; s = \"${s}b\"; }", "E0603");
	expect_error("own-push-borrow", "fn f(x: str) { var xs: [str] = []; xs.push(x); }", "E0601");
	expect_ok("own-moves", "struct S { n: own str }\nfn f(x: str) -> own S { let c = x.dup(); return S { n = c }; }\n"
		"fn main() { var xs: [borrow str] = []; xs.push(\"lit\"); var o: own str = \"x\"; o = \"${o}y\"; print(o); }");
	/* regressions: `some x.f()` binds the call; `var v: ?T = none` owns */
	expect_ok("own-some-postfix", "struct B { v: ?str }\nfn main() { var b = B { }; let s = \"x\"; b.v = some s.dup(); print(b.v ?? \"\"); }");
	expect_ok("own-none-var", "struct B { v: own ?str }\nfn main() { var t: ?str = none; t = some \"a\".dup(); let b = B { v = t }; print(b.v ?? \"\"); }");
	expect_ok("own-literal-promotes", "struct S { n: own str }\nfn main() { let s = S { n = \"lit\" }; print(s.n); }");
}

static void
test_errors(
	void
){
	expect_error("err-unhandled", "fn f() -> i64 ! GError { return 1; }\nfn main() { let x = f(); }", "E0416");
	expect_error("err-try-outside", "fn f() -> i64 ! GError { return 1; }\nfn main() { let x = f()?; }", "E0415");
	expect_error("err-try-infallible", "fn f() -> i64 { return 1; }\nfn g() ! GError { let x = f()?; }", "E0417");
	expect_error("err-fail-outside", "fn main() { fail(\"x\"); }", "E0415");
	expect_error("err-okerr-infallible", "fn f() -> i64 { return 1; }\nfn main() { match f() { ok v => print(\"\"), err e => print(\"\") } }", "E0417");
	expect_ok("err-ok", "fn f(n: i64) -> i64 ! GError { if n < 0 { fail(\"neg\"); } return n; }\n"
		"fn g() ! GError { let x = f(1)?; print(\"${x}\"); }\n"
		"fn main() { match g() { ok _ => print(\"ok\"), err e => print(e.message) } }");
}

static void
test_match(
	void
){
	expect_error("match-missing", "type C = A | B | D;\nfn f(c: C) -> i64 { return match c { A => 1, B => 2 }; }", "E0501");
	expect_error("match-missing-msg", "type C = A | B | D;\nfn f(c: C) -> i64 { return match c { A => 1 }; }", "missing B, D");
	expect_error("match-int", "fn f(n: i64) -> i64 { return match n { 1 => 1 }; }", "E0501");
	expect_error("match-opt", "fn f(n: ?i64) -> i64 { return match n { some x => x }; }", "missing none");
	expect_error("match-unreachable", "fn f(n: i64) -> i64 { return match n { _ => 1, 2 => 2 }; }", "E0502");
	expect_error("match-dup", "type C = A | B;\nfn f(c: C) -> i64 { return match c { A => 1, A => 2, B => 3 }; }", "E0502");
	expect_error("match-pattern-type", "fn f(n: i64) -> i64 { return match n { \"x\" => 1, _ => 2 }; }", "E0503");
	expect_error("match-variant", "type C = A | B;\nfn f(c: C) -> i64 { return match c { Z => 1, _ => 2 }; }", "E0306");
	expect_error("match-block-value", "fn f(n: i64) -> i64 { return match n { 1 => { print(\"x\"); }, _ => 2 }; }", "E0505");
	expect_ok("match-guards", "type T = | N { v: i64 } | E;\nfn f(t: T) -> i64 { return match t { N { v } if v > 1 => v, N { v = 0 } => 0, N { .. } => 1, E => 2 }; }");
	expect_ok("match-bool", "fn f(b: bool) -> i64 { return match b { true => 1, false => 0 }; }");
	expect_ok("match-diverge", "fn f(n: ?i64) -> i64 { let v = match n { some x => x, none => { return 0; } }; return v; }");
}

static void
test_control(
	void
){
	expect_error("ctl-missing-return", "fn f(n: i64) -> i64 { if n > 0 { return 1; } }", "E0413");
	expect_error("ctl-break", "fn main() { break; }", "E0412");
	expect_error("ctl-immutable", "fn main() { let x = 1; x = 2; }", "E0407");
	expect_error("ctl-const", "let C = 1;\nfn main() { C = 2; }", "E0407");
	expect_error("ctl-main", "fn main(a: i64) { }", "E0801");
	expect_error("ctl-return-unit", "fn f() { return 1; }", "E0401");
	expect_ok("ctl-diverge", "fn f(n: i64) -> i64 { if n > 0 { return 1; } else { return 2; } }\n"
		"fn g() -> i64 { while true { } }\nfn h() -> i64 { panic(\"x\"); }");
}

/* one case per diagnostic code not covered by tests/corpus/errors */
static void
test_codes(
	void
){
	Fx fx;

	expect_error("code-E0106", "fn main() { let c = 'ab'; }", "E0106");
	expect_error("code-E0202", "fn main() { let x = ; }", "E0202");
	expect_error("code-E0203", "fn f(x: 42) { }", "E0203");
	expect_error("code-E0203-bang", "fn f() -> i64 ! Oops { return 1; }", "E0203");
	expect_error("code-E0204", "fn f(n: i64) -> i64 { return match n { + => 1 }; }", "E0204");
	expect_error("code-E0208", "fn main() { print(\"${true:>4}\"); }", "E0208");
	expect_error("code-E0409", "struct P { a: i64, b: i64 }\nfn main() { let p = P { a = 1 }; }", "E0409");
	expect_error("code-E0411", "fn main() { if 1 { } }", "E0411");
	expect_error("code-E0418", "struct P { a: i64, a: i64 }", "E0418");
	expect_error("code-E0418-init", "struct P { a: i64 }\nfn main() { let p = P { a = 1, a = 2 }; }", "E0418");
	expect_error("code-E0504", "fn f(n: ?i64) -> i64 { return match n { some x if match x { _ => true } => 1, _ => 0 }; }", "E0504");
	expect_error("code-E0701", "fn f() -> i64 { return inline c (1) -> i64 { return 1; }; }", "E0701");
	expect_error("code-E0702", "fn f() -> i64 { return inline cobol () -> i64 { MOVE 1 }; }", "E0702");

	/* E0802: an import that names an unreadable file */
	check_files(&fx, "code-E0802", "main.tlw", "import dir.mod;\nfn main() { }\n", "dir/mod.tlw/x", "", NULL);
	g_assert_false(fx.ok);
	g_assert_nonnull(strstr(fx.diag.out->str, "E0303"));
	done(&fx);
	{
		Tlw0Arena *arena;
		Tlw0Diag diag;
		Tlw0Program *prog;

		arena = tlw0_arena_new();
		tlw0_diag_init(&diag);
		prog = tlw0_program_new(arena, &diag);
		g_assert_false(tlw0_program_load(prog, "/nonexistent/root.tlw", FALSE));
		g_assert_nonnull(strstr(diag.out->str, "E0802"));
		tlw0_program_free(prog);
		tlw0_diag_clear(&diag);
		tlw0_arena_free(arena);
	}
}

/* emitted C details that are easy to break */
static void
test_emit(
	void
){
	Fx fx;
	g_autofree gchar *c = NULL;
	Tlw0EmitOptions opts;

	check(&fx, "emit",
		"fn index(int: i64) -> i64 {\n"
		"\tlet x = int;\n"
		"\tif x > 0 {\n"
		"\t\tlet x = 2;\n"
		"\t\treturn x;\n"
		"\t}\n"
		"\treturn x;\n"
		"}\n"
		"fn main() { print(\"${index(1)}%\"); }\n");
	g_assert_true(fx.ok);
	opts.line_directives = FALSE;
	opts.out_name = "x.c";
	c = tlw0_emit_program(fx.prog, &opts);
	/* reserved C names are mangled, shadowed locals get unique names */
	g_assert_nonnull(strstr(c, "index_("));
	g_assert_nonnull(strstr(c, "gint64 int_"));
	g_assert_nonnull(strstr(c, "gint64 x_2"));
	/* a literal % survives printf */
	g_assert_nonnull(strstr(c, "%%"));
	/* tabs, never spaces, for indentation */
	g_assert_nonnull(strstr(c, "\n\treturn"));
	g_assert_null(strstr(c, "\n    "));
	done(&fx);
}

int
main(
	int     argc,
	char  **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/check/names", test_names);
	g_test_add_func("/check/modules", test_modules);
	g_test_add_func("/check/types", test_types);
	g_test_add_func("/check/ownership", test_ownership);
	g_test_add_func("/check/errors", test_errors);
	g_test_add_func("/check/match", test_match);
	g_test_add_func("/check/control", test_control);
	g_test_add_func("/check/codes", test_codes);
	g_test_add_func("/check/emit", test_emit);
	return g_test_run();
}
