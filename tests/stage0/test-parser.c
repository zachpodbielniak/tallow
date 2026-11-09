/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * test-parser.c - tallow0 parser: items, signatures, precedence,
 * patterns, interpolation parts, statements, subset rejections and
 * error recovery.
 */

#include "tlw0-parser.h"

#include <string.h>

typedef struct
{
	Tlw0Arena  *arena;
	Tlw0Diag    diag;
	Tlw0Source  src;
	Tlw0Module *m;
} Fx;

static void
parse(
	Fx             *fx,
	const gchar    *text
){
	fx->arena = tlw0_arena_new();
	tlw0_diag_init(&fx->diag);
	fx->src.path = (gchar *)"t.tlw";
	fx->src.text = tlw0_arena_strdup(fx->arena, text);
	fx->src.len = strlen(text);
	fx->m = tlw0_parse_module(fx->arena, &fx->src, &fx->diag);
}

static void
done(
	Fx *fx
){
	tlw0_diag_clear(&fx->diag);
	tlw0_arena_free(fx->arena);
}

static Tlw0Item *
item(
	Fx     *fx,
	guint   i
){
	return g_ptr_array_index(fx->m->items, i);
}

static Tlw0Stmt *
stmt(
	Tlw0Item   *fn,
	guint       i
){
	return g_ptr_array_index(fn->body->stmts, i);
}

static void
test_items(
	void
){
	Fx fx;
	Tlw0Item *it;

	parse(&fx,
		"module a.b prefix \"ab\";\n"
		"import x.y;\nimport z as Z;\n"
		"extern include \"math.h\";\n"
		"extern type Buf = \"GString\" free \"tlw_buf_free\";\n"
		"extern fn sqrt(x: f64) -> f64 = \"sqrt\";\n"
		"struct P { x: i64, y: i64; }\n"
		"type C = Red | Green;\n"
		"type E = | F { n: own str } | D;\n"
		"let MAX = 3;\n"
		"fn f(a: own str, b: ?i64) -> own str ! GError { return a; }\n");
	g_assert_cmpuint(fx.diag.errors, ==, 0);
	g_assert_cmpstr(fx.m->name, ==, "a.b");
	g_assert_cmpstr(fx.m->c_prefix, ==, "ab");
	g_assert_cmpuint(fx.m->imports->len, ==, 2);
	g_assert_cmpstr(((Tlw0Import *)g_ptr_array_index(fx.m->imports, 1))->alias, ==, "Z");
	g_assert_cmpint(item(&fx, 0)->kind, ==, TLW0_I_INCLUDE);
	it = item(&fx, 1);
	g_assert_cmpint(it->kind, ==, TLW0_I_EXTERN_TYPE);
	g_assert_cmpstr(it->cname, ==, "GString");
	g_assert_cmpstr(it->free_fn, ==, "tlw_buf_free");
	g_assert_cmpstr(item(&fx, 2)->cname, ==, "sqrt");
	g_assert_cmpuint(item(&fx, 3)->fields->len, ==, 2);
	g_assert_true(item(&fx, 4)->is_enum);
	g_assert_false(item(&fx, 5)->is_enum);
	g_assert_cmpint(item(&fx, 6)->kind, ==, TLW0_I_CONST);
	it = item(&fx, 7);
	g_assert_true(it->fallible);
	g_assert_cmpint(it->ret->own, ==, TLW0_OWN_OWN);
	g_assert_true(((Tlw0Param *)g_ptr_array_index(it->params, 1))->type_expr->nullable);
	done(&fx);
}

static void
test_signatures(
	void
){
	Fx fx;
	Tlw0Item *it;

	parse(&fx,
		"area :: borrow Shape -> f64\n"
		"area(s) = 1.0\n"
		"host :: () -> own str\n"
		"host() { return \"h\"; }\n"
		"say :: str -> () ! GError\n"
		"say(m) { print(m); }\n");
	g_assert_cmpuint(fx.diag.errors, ==, 0);
	it = item(&fx, 0);
	g_assert_cmpstr(it->name, ==, "area");
	g_assert_true(it->from_sig);
	g_assert_cmpuint(it->params->len, ==, 1);
	g_assert_cmpint(stmt(it, 0)->kind, ==, TLW0_S_RETURN);
	g_assert_cmpuint(item(&fx, 1)->params->len, ==, 0);
	g_assert_null(item(&fx, 2)->ret);
	g_assert_true(item(&fx, 2)->fallible);
	done(&fx);

	parse(&fx, "f :: i64 -> i64\n");
	g_assert_nonnull(strstr(fx.diag.out->str, "E0205"));
	done(&fx);
	parse(&fx, "f :: i64 -> i64\nf(a, b) = a\n");
	g_assert_nonnull(strstr(fx.diag.out->str, "E0206"));
	done(&fx);
	parse(&fx, "g(a) = a\n");
	g_assert_nonnull(strstr(fx.diag.out->str, "E0206"));
	done(&fx);
}

static void
test_precedence(
	void
){
	Fx fx;
	Tlw0Expr *e;

	parse(&fx, "fn f() { let x = a || b && c == d + e * g ?? h; }");
	g_assert_cmpuint(fx.diag.errors, ==, 0);
	e = stmt(item(&fx, 0), 0)->expr;
	/* ?? is loosest */
	g_assert_cmpint(e->kind, ==, TLW0_E_COALESCE);
	e = e->a;
	g_assert_cmpint(e->op, ==, TLW0_OP_OR);
	g_assert_cmpint(e->b->op, ==, TLW0_OP_AND);
	g_assert_cmpint(e->b->b->op, ==, TLW0_OP_EQ);
	g_assert_cmpint(e->b->b->b->op, ==, TLW0_OP_ADD);
	g_assert_cmpint(e->b->b->b->b->op, ==, TLW0_OP_MUL);
	done(&fx);

	parse(&fx, "fn f() { let x = -a.b(1)[2]? as i64; let y = -5; let z = !p is Q; }");
	g_assert_cmpuint(fx.diag.errors, ==, 0);
	e = stmt(item(&fx, 0), 0)->expr;
	g_assert_cmpint(e->kind, ==, TLW0_E_UNARY);
	g_assert_cmpint(e->a->kind, ==, TLW0_E_CAST);
	g_assert_cmpint(e->a->a->kind, ==, TLW0_E_TRY);
	g_assert_cmpint(e->a->a->a->kind, ==, TLW0_E_INDEX);
	g_assert_cmpint(e->a->a->a->a->kind, ==, TLW0_E_CALL);
	e = stmt(item(&fx, 0), 1)->expr;
	g_assert_cmpint(e->kind, ==, TLW0_E_INT);
	g_assert_cmpint(e->ival, ==, -5);
	e = stmt(item(&fx, 0), 2)->expr;
	g_assert_cmpint(e->kind, ==, TLW0_E_UNARY);
	g_assert_cmpint(e->a->kind, ==, TLW0_E_IS);
	done(&fx);
}

static void
test_literals_and_interpolation(
	void
){
	Fx fx;
	Tlw0Expr *e;
	Tlw0StrPart *part;

	parse(&fx, "fn f() { let s = \"a\\t${x + 1:>8}b${y}\"; let c = '\\n'; let m = {\"k\": 1}; let a = [1, 2]; }");
	g_assert_cmpuint(fx.diag.errors, ==, 0);
	e = stmt(item(&fx, 0), 0)->expr;
	g_assert_cmpint(e->kind, ==, TLW0_E_STRING);
	g_assert_cmpuint(e->parts->len, ==, 4);
	part = g_ptr_array_index(e->parts, 0);
	g_assert_cmpstr(part->text, ==, "a\t");
	part = g_ptr_array_index(e->parts, 1);
	g_assert_cmpint(part->expr->kind, ==, TLW0_E_BINARY);
	g_assert_cmpstr(part->spec, ==, ">8");
	/* the interpolated expression carries its real column */
	g_assert_cmpint(part->expr->a->loc.col, ==, 24);
	g_assert_cmpint(stmt(item(&fx, 0), 1)->expr->ival, ==, '\n');
	g_assert_cmpint(stmt(item(&fx, 0), 2)->expr->kind, ==, TLW0_E_MAP);
	g_assert_cmpint(stmt(item(&fx, 0), 3)->expr->kind, ==, TLW0_E_ARRAY);
	done(&fx);

	parse(&fx, "fn f() { let s = \"${}\"; }");
	g_assert_nonnull(strstr(fx.diag.out->str, "E0108"));
	done(&fx);
	parse(&fx, "fn f() { let s = \"\\q\"; }");
	g_assert_nonnull(strstr(fx.diag.out->str, "E0104"));
	done(&fx);
}

static void
test_patterns(
	void
){
	Fx fx;
	Tlw0Expr *m;
	Tlw0MatchArm *arm;

	parse(&fx,
		"fn f() { match x {\n"
		"  File { name, size = 0, .. } if size > 1 => a,\n"
		"  E.Dir { name: n } => { b(); c }\n"
		"  some y => d,\n"
		"  none => e,\n"
		"  ok v => g,\n"
		"  err _ => h,\n"
		"  -1 => i,\n"
		"  \"s\" => j,\n"
		"  'c' => k,\n"
		"  true => l,\n"
		"  _ => z,\n"
		"} }");
	g_assert_cmpuint(fx.diag.errors, ==, 0);
	m = stmt(item(&fx, 0), 0)->expr;
	g_assert_cmpuint(m->arms->len, ==, 11);
	arm = g_ptr_array_index(m->arms, 0);
	g_assert_cmpint(arm->pat->kind, ==, TLW0_P_VARIANT);
	g_assert_cmpuint(arm->pat->fields->len, ==, 2);
	g_assert_nonnull(arm->guard);
	arm = g_ptr_array_index(m->arms, 1);
	g_assert_cmpstr(arm->pat->name, ==, "E.Dir");
	g_assert_cmpint(arm->body->kind, ==, TLW0_E_BLOCK);
	g_assert_nonnull(arm->body->value);
	g_assert_cmpint(((Tlw0MatchArm *)g_ptr_array_index(m->arms, 2))->pat->kind, ==, TLW0_P_SOME);
	g_assert_cmpint(((Tlw0MatchArm *)g_ptr_array_index(m->arms, 4))->pat->kind, ==, TLW0_P_OK);
	g_assert_cmpint(((Tlw0MatchArm *)g_ptr_array_index(m->arms, 5))->pat->kind, ==, TLW0_P_ERR);
	g_assert_cmpint(((Tlw0MatchArm *)g_ptr_array_index(m->arms, 6))->pat->ival, ==, -1);
	g_assert_cmpint(((Tlw0MatchArm *)g_ptr_array_index(m->arms, 10))->pat->kind, ==, TLW0_P_WILD);
	done(&fx);
}

static void
test_statements(
	void
){
	Fx fx;
	Tlw0Item *fn;

	parse(&fx,
		"fn f() {\n"
		"  var x: own str = \"a\";\n"
		"  x = \"b\"; n += 1; a.b = c; xs[0] = d;\n"
		"  if a { } else if b { } else { }\n"
		"  while c { break; continue; }\n"
		"  for k, v in m { } for i in 0..n { }\n"
		"  { return; }\n"
		"}");
	g_assert_cmpuint(fx.diag.errors, ==, 0);
	fn = item(&fx, 0);
	g_assert_true(stmt(fn, 0)->mutable_);
	g_assert_cmpint(stmt(fn, 0)->type_expr->own, ==, TLW0_OWN_OWN);
	g_assert_cmpint(stmt(fn, 2)->kind, ==, TLW0_S_ASSIGN);
	g_assert_true(stmt(fn, 2)->compound);
	g_assert_cmpint(stmt(fn, 5)->else_->kind, ==, TLW0_S_IF);
	g_assert_cmpstr(stmt(fn, 7)->name2, ==, "v");
	g_assert_true(stmt(fn, 8)->range);
	g_assert_cmpint(stmt(fn, 9)->kind, ==, TLW0_S_BLOCK);
	done(&fx);

	parse(&fx, "fn f() { 1 + 2 = 3; }");
	g_assert_nonnull(strstr(fx.diag.out->str, "E0207"));
	done(&fx);
}

static void
test_subset_rejections(
	void
){
	static const gchar *const cases[] = {
		"fn f() { let g = \\x -> x; }",
		"fn f() { let s = $(ls); }",
		"fn f() { let t = (1, 2); }",
		"pure fn f() { }",
		"async fn f() { }",
		"iface D { }",
		"@gtype(final) struct S { }",
		"import Gtk from gir \"Gtk-4.0\";",
		"fn f() { xs |> g; }",
		"test \"x\" { }",
		"fn f() { let h = \"\"\"\n  x\n  \"\"\"; }",
		"fn f() { let d = .vertical; }",
	};
	gsize i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		Fx fx;

		parse(&fx, cases[i]);
		if (strstr(fx.diag.out->str, "E0209") == NULL)
			g_error("no E0209 for: %s\n%s", cases[i], fx.diag.out->str);
		done(&fx);
	}
}

static void
test_recovery(
	void
){
	Fx fx;

	/* regression: a malformed import path must not be kept (robustness crash) */
	parse(&fx, "import ;\nimport 3;\nimport a.module.type as T;\nfn f() { }\n");
	g_assert_cmpuint(fx.diag.errors, >=, 1);
	g_assert_cmpuint(fx.m->imports->len, ==, 1);
	g_assert_cmpstr(((Tlw0Import *)g_ptr_array_index(fx.m->imports, 0))->path, ==, "a.module.type");
	done(&fx);

	/* a bad item does not hide later ones, and one mistake gives one error */
	parse(&fx, "fn f() { let x = 1 }\nfn g() { }\n%%\nfn h() { }\n");
	g_assert_cmpuint(fx.diag.errors, <=, 3);
	g_assert_cmpuint(fx.m->items->len, ==, 3);
	done(&fx);
}

int
main(
	int     argc,
	char  **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/parser/items", test_items);
	g_test_add_func("/parser/signatures", test_signatures);
	g_test_add_func("/parser/precedence", test_precedence);
	g_test_add_func("/parser/literals", test_literals_and_interpolation);
	g_test_add_func("/parser/patterns", test_patterns);
	g_test_add_func("/parser/statements", test_statements);
	g_test_add_func("/parser/subset", test_subset_rejections);
	g_test_add_func("/parser/recovery", test_recovery);
	return g_test_run();
}
