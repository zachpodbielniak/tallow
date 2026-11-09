/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw0-ast.c - node constructors. Nodes live in the arena; collections
 * inside them are arena-owned pointer arrays created on demand.
 */

#include "tlw0-ast.h"

Tlw0Expr *
tlw0_expr_new(
	Tlw0Arena      *arena,
	Tlw0ExprKind    kind,
	const Tlw0Loc  *loc
){
	Tlw0Expr *e;

	e = TLW0_NEW(arena, Tlw0Expr);
	e->kind = kind;
	e->loc = *loc;
	e->variant_idx = -1;
	return e;
}

Tlw0Stmt *
tlw0_stmt_new(
	Tlw0Arena      *arena,
	Tlw0StmtKind    kind,
	const Tlw0Loc  *loc
){
	Tlw0Stmt *s;

	s = TLW0_NEW(arena, Tlw0Stmt);
	s->kind = kind;
	s->loc = *loc;
	return s;
}

Tlw0Pattern *
tlw0_pattern_new(
	Tlw0Arena      *arena,
	Tlw0PatKind     kind,
	const Tlw0Loc  *loc
){
	Tlw0Pattern *p;

	p = TLW0_NEW(arena, Tlw0Pattern);
	p->kind = kind;
	p->loc = *loc;
	p->variant_idx = -1;
	return p;
}

Tlw0Item *
tlw0_item_new(
	Tlw0Arena      *arena,
	Tlw0ItemKind    kind,
	const Tlw0Loc  *loc
){
	Tlw0Item *it;

	it = TLW0_NEW(arena, Tlw0Item);
	it->kind = kind;
	it->loc = *loc;
	return it;
}

Tlw0TypeExpr *
tlw0_type_expr_new(
	Tlw0Arena          *arena,
	Tlw0TypeExprKind    kind,
	const Tlw0Loc      *loc
){
	Tlw0TypeExpr *t;

	t = TLW0_NEW(arena, Tlw0TypeExpr);
	t->kind = kind;
	t->loc = *loc;
	return t;
}
