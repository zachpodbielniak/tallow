/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * test-check.c - the front end's verdicts, one small program at a time.
 *
 * Each case writes a program (or a few module files) to a scratch
 * directory and runs `tallow check` on it: expect_ok wants exit 0,
 * expect_error wants exit 1 and the given code or text on stderr. This
 * keeps one case per diagnostic code that tests/corpus/errors does not
 * already cover (the lexer and parser codes in particular); before 0.11.0
 * the same cases ran in-process against tallow0.
 */

#include "tlw-test.h"

#include <string.h>

/* writes NAME, TEXT pairs (the first is the root) and checks the root */
static void
check_files(
	TlwRun         *r,
	const gchar    *tag,
	...
){
	va_list ap;
	const gchar *name;
	const TlwCompiler *c;
	guint n;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *root = NULL;

	c = tlw_test_compilers(&n);
	g_assert_cmpuint(n, >=, 1);
	dir = tlw_test_tmpdir(tag);
	va_start(ap, tag);
	while ((name = va_arg(ap, const gchar *)) != NULL) {
		const gchar *text;
		g_autofree gchar *path = NULL;
		g_autofree gchar *parent = NULL;

		text = va_arg(ap, const gchar *);
		path = g_build_filename(dir, name, NULL);
		parent = g_path_get_dirname(path);
		g_mkdir_with_parents(parent, 0755);
		g_assert_true(g_file_set_contents_full(path, text, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0644, NULL));
		if (root == NULL)
			root = g_strdup(name);
	}
	va_end(ap);
	tlw_test_render(&c[0], root, dir, NULL, r);
}

/* a rejected run (exit 1) whose stderr names CODE; clears R */
static void
expect_code(
	TlwRun         *r,
	const gchar    *code
){
	if (r->status != 1 || r->err == NULL || strstr(r->err, code) == NULL)
		g_error("expected %s (exit 1), got exit %d:\n%s", code, r->status, r->err != NULL ? r->err : "");
	tlw_run_clear(r);
}

static void
expect_error(
	const gchar    *tag,
	const gchar    *src,
	const gchar    *code
){
	TlwRun r;

	check_files(&r, tag, "main.tlw", src, NULL);
	if (r.status != 1 || strstr(r.err, code) == NULL)
		g_error("%s: expected %s (exit 1), got exit %d:\n%s", tag, code, r.status, r.err);
	tlw_run_clear(&r);
}

static void
expect_ok(
	const gchar    *tag,
	const gchar    *src
){
	TlwRun r;

	check_files(&r, tag, "main.tlw", src, NULL);
	if (r.status != 0)
		g_error("%s: unexpected errors (exit %d):\n%s", tag, r.status, r.err);
	tlw_run_clear(&r);
}

/* a program that is accepted (exit 0) with exactly @n warnings of @code */
static void
expect_warnings(
	const gchar    *tag,
	const gchar    *src,
	const gchar    *code,
	guint           n
){
	g_autofree gchar *want = g_strdup_printf("warning[%s]", code);
	const gchar *p;
	guint got = 0;
	TlwRun r;

	check_files(&r, tag, "main.tlw", src, NULL);
	for (p = strstr(r.err, want); p != NULL; p = strstr(p + 1, want))
		got++;
	if (r.status != 0 || got != n)
		g_error("%s: expected %u of %s and exit 0, got %u and exit %d:\n%s", tag, n, code, got, r.status, r.err);
	tlw_run_clear(&r);
}

/*
 * test_warnings:
 *
 * warnings (0.40) leave the exit status alone; W1701 marks `.unwrap()`
 * outside test code, once per place even in several generic instances.
 */
static void
test_warnings(
	void
){
	TlwRun r;

	expect_warnings("warn-unwrap", "fn main() { let a: ?i64 = 1; print(\"${a.unwrap()}\"); }", "W1701", 1);
	expect_warnings("warn-unwrap-lambda",
		"fn f(g: fn() -> i64) -> i64 { return g(); }\n"
		"fn main() { print(\"${f(\\() { let a: ?i64 = 1; return a.unwrap(); })}\"); }", "W1701", 1);
	expect_warnings("warn-unwrap-generic",
		"pure fn g<T>(x: T) -> i64 { let a: ?i64 = 1; return a.unwrap(); }\n"
		"fn main() { print(\"${g(1)} ${g(true)} ${g(\"s\")}\"); }", "W1701", 1);
	expect_warnings("warn-unwrap-test",
		"test \"t\" { let a: ?i64 = 1; assert(a.unwrap() == 1); }\n"
		"prop \"p\" (n: i64) { let a: ?i64 = n; assert(a.unwrap() == n); }\n"
		"fn main() { }", "W1701", 0);
	expect_warnings("warn-expect", "fn main() { let a: ?i64 = 1; print(\"${a.expect(\"set\")}\"); }", "W1701", 0);

	/* W1702: a name that measures something, with a bare number type */
	expect_warnings("warn-measure-let", "fn main() { let timeout: i64 = 5000; print(\"${timeout}\"); }", "W1702", 1);
	expect_warnings("warn-measure-literal", "fn main() { let timeout_ms = 5000; print(\"${timeout_ms}\"); }", "W1702", 1);
	expect_warnings("warn-measure-decls",
		"let MAX_DELAY = 30;\nstruct S { size_bytes: i64, rate_hz: ?f64 }\ntype T = A { age_days: i64 } | B;\n"
		"fn wait(poll_interval: i64) { print(\"${poll_interval}\"); }\nfn main() { wait(MAX_DELAY); }", "W1702", 5);
	expect_warnings("warn-measure-unit",
		"unit ms;\nunit byte;\nnewtype Ttl = i64<ms>;\nstruct S { size_bytes: i64<byte>, ttl: Ttl }\n"
		"fn wait(timeout: i64<ms>) { print(\"${timeout}\"); }\nfn main() { wait(5<ms>); }", "W1702", 0);
	expect_warnings("warn-measure-plain",
		"struct S { count: i64, ratio: f64, index: i64, n_bytes: i64, bytes: [u8], second: i64 }\n"
		"extern fn c_sleep(secs: int) -> int = \"sleep\";\n"
		"fn main() { let ms = 4; let elapsed = [1, 2].len(); print(\"${ms} ${elapsed}\"); }", "W1702", 0);
	expect_warnings("warn-measure-claim",
		"unit ms;\nfn wait(t: i64<ms>) { print(\"${t}\"); }\n"
		"fn main() { let n = 5; wait(n as i64<ms>); wait(5<ms>); wait([1].len() as i64<ms>); }", "W1702", 1);
	expect_warnings("warn-measure-strip",
		"unit ms;\nfn main() { let t = 5<ms>; let u = 6<ms>; let i = 3;\n"
		"\tprint(\"${(t as i64) + 5} ${t as i64 > 0} ${(t as i64) - (u as i64)}\");\n"
		"\tprint(\"${(t as i64) + i} ${(t as i64) * 2} ${t + u}\"); }", "W1702", 3);

	/* beside errors, both are counted */
	check_files(&r, "warn-and-error", "main.tlw",
		"fn main() { let a: ?i64 = 1; print(\"${a.unwrap()}\"); print(nope); }", NULL);
	g_assert_cmpint(r.status, ==, 1);
	g_assert_nonnull(strstr(r.err, "tallow: 1 error, 1 warning"));
	tlw_run_clear(&r);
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
	TlwRun r;

	check_files(&r, "modules",
		"main.tlw", "import util.text;\nimport util.math as M;\nfn main() { print(shout(\"x\")); print(\"${M.sq(3)}\"); }\n",
		"util/text.tlw", "module util.text;\nfn shout(s: str) -> own str { return s.upper(); }\n",
		"util/math.tlw", "module util.math;\nfn sq(n: i64) -> i64 { return n * n; }\n",
		NULL);
	if (r.status != 0)
		g_error("%s", r.err);
	tlw_run_clear(&r);

	check_files(&r, "modules-missing", "main.tlw", "import no.such;\nfn main() { }\n", NULL);
	expect_code(&r, "E0303");

	check_files(&r, "modules-mismatch",
		"main.tlw", "import a.b;\nfn main() { }\n",
		"a/b.tlw", "module a.c;\n", NULL);
	expect_code(&r, "E0309");

	check_files(&r, "modules-ambiguous",
		"main.tlw", "import p;\nimport q;\nfn main() { print(dup2()); }\n",
		"p.tlw", "module p;\nfn dup2() -> str { return \"p\"; }\n",
		"q.tlw", "module q;\nfn dup2() -> str { return \"q\"; }\n", NULL);
	expect_code(&r, "E0305");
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
	/* regression: a type-variable return or parameter on main crashed the checker */
	expect_error("ctl-main-tvar-ret", "fn main() -> nti {\n\treturn 0;\n}\n", "E0801");
	expect_error("ctl-main-tvar-arg", "fn main(args: a) { }", "E0801");
	/* regression: a binding of a temporary match scrutinee escaped the statement (use after free) */
	expect_error("match-temp-escape", "struct S { n: i64 }\nfn mk() -> own ?S = some S { n = 1 };\n"
		"fn main() {\n\tlet s = match mk() {\n\t\tsome x => x,\n\t\tnone => return,\n\t};\n\tprint(\"${s.n}\");\n}\n",
		"borrows from the `match` scrutinee");
	expect_ok("match-temp-bound", "struct S { n: i64 }\nfn mk() -> own ?S = some S { n = 1 };\n"
		"fn main() {\n\tlet r = mk();\n\tlet s = match r {\n\t\tsome x => x,\n\t\tnone => return,\n\t};\n\tprint(\"${s.n}\");\n}\n");
	/* tuples inside arrays and maps, and element assignment, are accepted
	 * since 0.14 (leaks/tuple_collections runs them under LeakSanitizer) */
	expect_ok("tuple-array-literal", "fn main() {\n\tlet xs = [(1, 2)];\n\tprint(\"${xs.len()}\");\n}\n");
	expect_ok("tuple-map-literal", "fn main() {\n\tlet m = {\"a\": (1, 2)};\n\tprint(\"${m.len()}\");\n}\n");
	expect_ok("tuple-elem-assign", "fn main() {\n\tvar t = (1, 2);\n\tt.0 = 3;\n\tprint(\"${t.0}\");\n}\n");
	/* an optional tuple written as a type is still reserved */
	expect_error("tuple-optional-type", "fn f() -> ?(i64, i64) {\n\treturn none;\n}\nfn main() { }\n", "an optional tuple");
	/* regressions: an invalid escape is reported at the backslash, with the
	 * escape spelled out; type parameters on a `type` are generic sums (0.15) */
	expect_error("escape-caret", "fn main() { let s = \"ab\\q\"; }", "main.tlw:1:24: error[E0104]: invalid escape sequence `\\q`");
	expect_ok("type-params-generic", "type Opt<T> = Some { v: T } | Nothing;\nfn main() { }\n");
	/* regressions: a 1-2 character @gtype name failed only at run time; emitting a
	 * signal with a result produced C that gcc rejects */
	expect_error("gtype-short-name", "@gtype\nstruct Q { n: i64 }\nfn main() { }\n", "E0420");
	/* emitting a signal with a result works since 0.14 (leaks/gtype_props runs it) */
	expect_ok("signal-emit-result", "@gtype\nstruct Animal { @signal ask(n: i64) -> i64; }\n"
		"fn main() {\n\tlet a = Animal { };\n\tlet r = a.ask.emit(1);\n\tprint(\"${r}\");\n}\n");
	/* regression: a method call through a constraint on an unknown interface crashed */
	expect_error("iface-unknown-constraint", "struct P { x: i64 }\niface Show {\n\tfn show(self) -> own str;\n}\n"
		"impl Show for P {\n\tfn show(self) -> own str {\n\t\treturn \"p\".dup();\n\t}\n}\n"
		"first :: Shw a => [a] -> own str\nfirst(xs) {\n\treturn xs[0].show();\n}\nfn main() { }\n", "E0302");
	/* regression: a type-variable return on an impl method crashed ty_equal */
	expect_error("impl-tvar-ret", "struct P { x: i64 }\niface Show {\n\tfn show(self) -> own str;\n}\n"
		"impl Show for P {\n\tfn show(self) -> foo {\n\t\treturn \"x\";\n\t}\n}\nfn main() { }\n", "E0311");
	expect_error("ctl-return-unit", "fn f() { return 1; }", "E0401");
	expect_ok("ctl-diverge", "fn f(n: i64) -> i64 { if n > 0 { return 1; } else { return 2; } }\n"
		"fn g() -> i64 { while true { } }\nfn h() -> i64 { panic(\"x\"); }");
}

/* lexer and parser codes */
static void
test_syntax(
	void
){
	expect_error("syn-E0102", "fn main() { let s = \"unterminated\n}\n", "E0102");
	expect_error("syn-E0103", "fn main() { }\n/* never closed", "E0103");
	expect_error("syn-E0104", "fn main() { let s = \"\\q\"; }", "E0104");
	expect_error("syn-E0105", "fn main() { let n = 12abc; }", "E0105");
	expect_error("syn-E0106", "fn main() { let c = 'ab'; }", "E0106");
	expect_error("syn-E0107", "fn f() -> i64 { return inline c () -> i64 { unclosed", "E0107");
	expect_error("syn-E0108", "fn main() { let s = \"${}\"; }", "E0108");
	expect_error("syn-E0202", "fn main() { let x = ; }", "E0202");
	expect_error("syn-E0203", "fn f(x: 42) { }", "E0203");
	expect_error("syn-E0204", "fn f(n: i64) -> i64 { return match n { + => 1 }; }", "E0204");
	expect_error("syn-E0205", "f :: i64 -> i64\nfn main() { }\n", "E0205");
	expect_error("syn-E0207", "fn main() { 1 + 2 = 3; }", "E0207");
	expect_error("syn-E0208", "fn main() { print(\"${true:>4}\"); }", "E0208");
}

/* @head, then @open @n times, @mid, @close @n times, @tail */
static gchar *
nested(
	const gchar    *head,
	const gchar    *open,
	const gchar    *mid,
	const gchar    *close,
	const gchar    *tail,
	guint           n
){
	GString *s;
	guint i;

	s = g_string_new(head);
	for (i = 0; i < n; i++)
		g_string_append(s, open);
	g_string_append(s, mid);
	for (i = 0; i < n; i++)
		g_string_append(s, close);
	g_string_append(s, tail);
	return g_string_free(s, FALSE);
}

/*
 * E0210: the compiler runs in a host's process on sources it does not
 * trust, so nesting is bounded before it is a stack overflow. Each shape
 * is refused when it is absurdly deep and accepted at a depth nobody
 * writes by hand.
 */
static void
test_nesting(
	void
){
	static const struct {
		const gchar *tag;
		const gchar *head;
		const gchar *open;
		const gchar *mid;
		const gchar *close;
		const gchar *tail;
		guint ok;
	} shapes[] = {
		{ "parens", "fn main() {\n\tlet x = ", "(", "1", ")", ";\n}\n", 200 },
		{ "unary", "fn main() {\n\tlet x = ", "!", "true", "", ";\n}\n", 200 },
		{ "chain", "fn main() {\n\tlet y = 1;\n\tlet x = y", " + y", "", "", ";\n}\n", 900 },
		{ "right", "fn main() {\n\tlet y = 1;\n\tlet x = ", "y + (", "y", ")", ";\n}\n", 200 },
		{ "methods", "fn main() {\n\tlet x = \"a\"", ".trim()", "", "", ";\n}\n", 400 },
		{ "blocks", "fn main() {\n", "{", "", "}", "\n}\n", 200 },
		{ "else-if", "fn main() {\n\tlet y = 1;\n\t", "if y == 2 { } else ", "{ }", "", "\n}\n", 200 },
		{ "types", "fn f(x: ", "[", "i64", "]", ") {\n}\nfn main() {\n}\n", 200 },
		{ "match", "fn main() {\n\tlet y = 1;\n\tlet x = ", "match y { 2 => 0, _ => ", "1", " }", ";\n}\n", 100 },
		{ "patterns", "fn main() {\n\tmatch 1 {\n\t\t", "(", "_", ")", " => {}\n\t}\n}\n", 200 },
		{ "strings", "fn main() {\n\tprint(", "\"${", "\"a\"", "}\"", ");\n}\n", 20 },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(shapes); i++) {
		g_autofree gchar *bad = NULL;
		g_autofree gchar *good = NULL;

		bad = nested(shapes[i].head, shapes[i].open, shapes[i].mid, shapes[i].close, shapes[i].tail, 60000);
		expect_error(shapes[i].tag, bad, "E0210");
		good = nested(shapes[i].head, shapes[i].open, shapes[i].mid, shapes[i].close, shapes[i].tail, shapes[i].ok);
		expect_ok(shapes[i].tag, good);
	}
}

/* one case per checker code not covered by tests/corpus/errors */
static void
test_codes(
	void
){
	expect_error("code-E0409", "struct P { a: i64, b: i64 }\nfn main() { let p = P { a = 1 }; }", "E0409");
	expect_error("code-E0411", "fn main() { if 1 { } }", "E0411");
	expect_error("code-E0418", "struct P { a: i64, a: i64 }\nfn main() { }", "E0418");
	expect_error("code-E0418-init", "struct P { a: i64 }\nfn main() { let p = P { a = 1, a = 2 }; }", "E0418");
	expect_error("code-E0504", "fn f(n: ?i64) -> i64 { return match n { some x if match x { _ => true } => 1, _ => 0 }; }", "E0504");
	expect_error("code-E0701", "fn f() -> i64 { return inline c (1) -> i64 { return 1; }; }", "E0701");
	expect_error("code-E0702", "fn f() -> i64 { return inline cobol () -> i64 { MOVE 1 }; }", "E0702");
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
	g_test_add_func("/check/syntax", test_syntax);
	g_test_add_func("/check/nesting", test_nesting);
	g_test_add_func("/check/codes", test_codes);
	g_test_add_func("/check/warnings", test_warnings);
	return g_test_run();
}
