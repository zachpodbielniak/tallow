/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw0-parser.c - parser for the Tallow subset.
 *
 * Grammar summary (docs/reference/grammar.org has the full EBNF):
 *
 *   module   := ('module' path ('prefix' STRING)? ';')? import* item*
 *   import   := 'import' path ('as' IDENT)? ';'
 *   item     := fn | sig def | struct | sum | extern | const
 *   fn       := 'fn' IDENT '(' params ')' ('->' type)? ('!' 'GError')? body
 *   sig      := IDENT '::' type ('->' type)* ('!' 'GError')?
 *   def      := IDENT '(' names ')' body
 *   body     := block | '=' expr ';'?
 *
 * Expressions use precedence climbing; postfix forms (call, index,
 * field, `?`, `is`, `as`) bind tightest.
 */

#include "tlw0-parser.h"

#include <string.h>
#include <stdlib.h>

typedef struct
{
	Tlw0Arena  *arena;
	Tlw0Source *src;
	Tlw0Diag   *diag;
	GPtrArray  *toks;
	guint       pos;
	gboolean    no_struct;   /* struct literals disabled (if/while/match heads) */
	GHashTable *sigs;        /* name -> SigInfo* for pending :: signatures */
	gsize       err_at;      /* offset of the last reported error (+1) */
} Parser;

typedef struct
{
	gchar        *name;
	Tlw0Loc       loc;
	GPtrArray    *types;     /* parameter Tlw0TypeExpr* */
	Tlw0TypeExpr *ret;
	gboolean      fallible;
	gboolean      used;
} SigInfo;

static Tlw0Expr  *parse_expr(Parser *p);
static Tlw0Expr  *parse_unary(Parser *p);
static Tlw0Block *parse_block(Parser *p, gboolean arm_mode, Tlw0Expr **out_value);
static Tlw0TypeExpr *parse_type(Parser *p);
static Tlw0Pattern *parse_pattern(Parser *p);

/* ---------------------------------------------------------------------------
 * Token helpers
 * ------------------------------------------------------------------------- */

static Tlw0Token *
tok(
	Parser *p
){
	return g_ptr_array_index(p->toks, p->pos);
}

static Tlw0Token *
tok_at(
	Parser *p,
	guint   ahead
){
	guint i;

	i = p->pos + ahead;
	if (i >= p->toks->len)
		i = p->toks->len - 1;
	return g_ptr_array_index(p->toks, i);
}

static gboolean
at(
	Parser         *p,
	Tlw0TokKind     k
){
	return tok(p)->kind == k;
}

static Tlw0Token *
advance(
	Parser *p
){
	Tlw0Token *t;

	t = tok(p);
	if (t->kind != TLW0_TOK_EOF)
		p->pos++;
	return t;
}

static gboolean
accept(
	Parser         *p,
	Tlw0TokKind     k
){
	if (at(p, k)) {
		advance(p);
		return TRUE;
	}
	return FALSE;
}

static gboolean
at_ident(
	Parser         *p,
	const gchar    *word
){
	return at(p, TLW0_TOK_IDENT) && strcmp(tok(p)->text, word) == 0;
}

static const gchar *
describe(
	Tlw0Token  *t
){
	if (t->kind == TLW0_TOK_IDENT)
		return t->text;
	return tlw0_tok_name(t->kind);
}

static Tlw0Token *
expect(
	Parser         *p,
	Tlw0TokKind     k,
	const gchar    *what
){
	Tlw0Token *t;

	t = tok(p);
	if (t->kind == k)
		return advance(p);
	/* one mistake, one error: stay quiet until the parser has moved on */
	if (p->err_at != 0 && t->loc.offset + 1 <= p->err_at)
		return NULL;
	p->err_at = t->loc.offset + 1;
	tlw0_diag_error(p->diag, &t->loc, "E0201", "expected %s%s%s, found %s",
		tlw0_tok_name(k), what != NULL ? " " : "", what != NULL ? what : "",
		describe(t));
	return NULL;
}

static gchar *
expect_ident(
	Parser         *p,
	const gchar    *what
){
	Tlw0Token *t;

	t = tok(p);
	if (t->kind == TLW0_TOK_IDENT) {
		advance(p);
		return t->text;
	}
	tlw0_diag_error(p->diag, &t->loc, "E0201", "expected %s, found %s", what, describe(t));
	return NULL;
}

static void
subset_error(
	Parser         *p,
	const Tlw0Loc  *loc,
	const gchar    *feature,
	const gchar    *version
){
	tlw0_diag_error(p->diag, loc, "E0209",
		"%s is not part of the stage-0 subset (tallow0); it arrives in tallow %s",
		feature, version);
}

/*
 * skip_expr_tail:
 * After rejecting a construct, drop tokens up to the end of the
 * enclosing expression (`;`, `,` or an unmatched closer) so one subset
 * error does not cascade into parse errors.
 */
static void
skip_expr_tail(
	Parser *p
){
	gint depth;

	depth = 0;
	while (!at(p, TLW0_TOK_EOF)) {
		Tlw0TokKind k;

		k = tok(p)->kind;
		if (depth == 0 && (k == TLW0_TOK_SEMI || k == TLW0_TOK_COMMA || k == TLW0_TOK_RPAREN ||
		                   k == TLW0_TOK_RBRACKET || k == TLW0_TOK_RBRACE))
			return;
		if (k == TLW0_TOK_LPAREN || k == TLW0_TOK_LBRACKET || k == TLW0_TOK_LBRACE ||
		    k == TLW0_TOK_DOLLARPAREN)
			depth++;
		else if (k == TLW0_TOK_RPAREN || k == TLW0_TOK_RBRACKET || k == TLW0_TOK_RBRACE)
			depth--;
		advance(p);
	}
}

static gboolean
is_upper_ident(
	const gchar    *s
){
	return s != NULL && g_ascii_isupper(s[0]);
}

/* skip to something that can start an item: recovery after an error */
static void
sync_item(
	Parser *p
){
	while (!at(p, TLW0_TOK_EOF)) {
		Tlw0TokKind k;

		k = tok(p)->kind;
		if (k == TLW0_TOK_KW_FN || k == TLW0_TOK_KW_TYPE || k == TLW0_TOK_KW_STRUCT ||
		    k == TLW0_TOK_KW_EXTERN || k == TLW0_TOK_KW_IMPORT)
			return;
		if (k == TLW0_TOK_IDENT && tok(p)->loc.col == 1)
			return;
		advance(p);
	}
}

/* ---------------------------------------------------------------------------
 * Strings: escapes and interpolation
 * ------------------------------------------------------------------------- */

gchar *
tlw0_decode_escapes(
	Tlw0Arena      *arena,
	const gchar    *raw,
	gsize           len,
	const Tlw0Loc  *loc,
	Tlw0Diag       *diag
){
	GString *out;
	gsize i;

	out = g_string_sized_new(len);
	for (i = 0; i < len; i++) {
		gchar c;

		c = raw[i];
		if (c != '\\') {
			g_string_append_c(out, c);
			continue;
		}
		i++;
		if (i >= len)
			break;
		switch (raw[i]) {
		case 'n': g_string_append_c(out, '\n'); break;
		case 't': g_string_append_c(out, '\t'); break;
		case 'r': g_string_append_c(out, '\r'); break;
		case '0': g_string_append_c(out, '\0'); break;
		case '\\': g_string_append_c(out, '\\'); break;
		case '"': g_string_append_c(out, '"'); break;
		case '\'': g_string_append_c(out, '\''); break;
		case '$': g_string_append_c(out, '$'); break;
		case '{': g_string_append_c(out, '{'); break;
		case '}': g_string_append_c(out, '}'); break;
		case 'x':
			if (i + 2 < len + 1 && g_ascii_isxdigit(raw[i + 1]) && i + 2 < len &&
			    g_ascii_isxdigit(raw[i + 2])) {
				g_string_append_c(out, (gchar)(g_ascii_xdigit_value(raw[i + 1]) * 16 +
					g_ascii_xdigit_value(raw[i + 2])));
				i += 2;
				break;
			}
			/* fall through */
		default:
			tlw0_diag_error(diag, loc, "E0104", "invalid escape sequence `\\%c`", raw[i]);
		}
	}
	return tlw0_arena_take(arena, g_string_free_and_steal(out));
}

/* location of byte @offset in @src, computed by scanning from @from */
static Tlw0Loc
loc_at_offset(
	const Tlw0Loc  *from,
	gsize           offset
){
	Tlw0Loc loc;
	gsize i;

	loc = *from;
	for (i = from->offset; i < offset && i < from->src->len; i++) {
		if (from->src->text[i] == '\n') {
			loc.line++;
			loc.col = 1;
		} else {
			loc.col++;
		}
	}
	loc.offset = offset;
	return loc;
}

/* is @s a valid interpolation format spec: [<>]?0?width?(.prec)?conv? */
static gboolean
valid_spec(
	const gchar    *s
){
	const gchar *p;

	p = s;
	if (*p == '<' || *p == '>')
		p++;
	while (g_ascii_isdigit(*p))
		p++;
	if (*p == '.') {
		p++;
		if (!g_ascii_isdigit(*p))
			return FALSE;
		while (g_ascii_isdigit(*p))
			p++;
	}
	if (*p == 'x' || *p == 'X' || *p == 'o' || *p == 'e' || *p == 'f' || *p == 'g' || *p == 'd')
		p++;
	return *p == '\0' && p != s;
}

static Tlw0Expr *parse_sub_expr(Parser *p, gsize start, gsize end, const Tlw0Loc *loc);

/*
 * parse_string:
 * Split a string token into literal parts and ${expr[:spec]} parts.
 */
static Tlw0Expr *
parse_string(
	Parser     *p,
	Tlw0Token  *t
){
	Tlw0Expr *e;
	const gchar *raw;
	gsize len;
	gsize i;
	gsize lit_start;
	gsize body_off;

	e = tlw0_expr_new(p->arena, TLW0_E_STRING, &t->loc);
	e->parts = tlw0_arena_ptr_array(p->arena);
	raw = t->text;
	len = strlen(raw);
	body_off = t->loc.offset + (t->kind == TLW0_TOK_HEREDOC ? 3 : 1);
	lit_start = 0;
	i = 0;
	while (i <= len) {
		if (i == len || (raw[i] == '$' && i + 1 < len && raw[i + 1] == '{' &&
		                 (i == 0 || raw[i - 1] != '\\'))) {
			/* flush literal text */
			if (i > lit_start) {
				Tlw0StrPart *part;

				part = TLW0_NEW(p->arena, Tlw0StrPart);
				part->loc = t->loc;
				part->text = tlw0_decode_escapes(p->arena, raw + lit_start, i - lit_start,
					&t->loc, p->diag);
				g_ptr_array_add(e->parts, part);
			}
			if (i == len)
				break;
			{
				gsize j;
				gint depth;
				gsize colon;
				gsize inner_end;
				Tlw0StrPart *part;
				Tlw0Loc inner_loc;
				gboolean in_str;

				/* find the matching '}' and the last top-level ':' */
				j = i + 2;
				depth = 1;
				colon = 0;
				in_str = FALSE;
				while (j < len) {
					if (in_str) {
						if (raw[j] == '\\')
							j++;
						else if (raw[j] == '"')
							in_str = FALSE;
					} else if (raw[j] == '"') {
						in_str = TRUE;
					} else if (raw[j] == '{' || raw[j] == '(' || raw[j] == '[') {
						depth++;
					} else if (raw[j] == '}' || raw[j] == ')' || raw[j] == ']') {
						depth--;
						if (depth == 0)
							break;
					} else if (raw[j] == ':' && depth == 1 && j + 1 < len && raw[j + 1] != ':' &&
					           raw[j - 1] != ':') {
						colon = j;
					}
					j++;
				}
				part = TLW0_NEW(p->arena, Tlw0StrPart);
				inner_end = j;
				if (colon != 0) {
					gchar *spec;

					spec = tlw0_arena_strndup(p->arena, raw + colon + 1, j - colon - 1);
					if (valid_spec(spec)) {
						part->spec = spec;
						inner_end = colon;
					}
				}
				inner_loc = loc_at_offset(&t->loc, body_off + i + 2);
				part->loc = inner_loc;
				part->expr = parse_sub_expr(p, body_off + i + 2, body_off + inner_end, &inner_loc);
				g_ptr_array_add(e->parts, part);
				i = j + 1;
				lit_start = i;
				continue;
			}
		}
		if (raw[i] == '\\')
			i++;
		i++;
	}
	return e;
}

/* parse an interpolated expression by re-lexing its source range */
static Tlw0Expr *
parse_sub_expr(
	Parser         *p,
	gsize           start,
	gsize           end,
	const Tlw0Loc  *loc
){
	Parser sub;
	Tlw0Expr *e;

	memset(&sub, 0, sizeof(sub));
	sub.arena = p->arena;
	sub.src = p->src;
	sub.diag = p->diag;
	sub.sigs = p->sigs;
	sub.toks = tlw0_lex(p->arena, p->src, loc, start, end, p->diag);
	if (sub.toks->len == 1) {
		tlw0_diag_error(p->diag, loc, "E0108", "empty interpolation `${}`");
		return tlw0_expr_new(p->arena, TLW0_E_BOOL, loc);
	}
	e = parse_expr(&sub);
	if (!at(&sub, TLW0_TOK_EOF))
		tlw0_diag_error(p->diag, &tok(&sub)->loc, "E0108",
			"unexpected %s in interpolation", describe(tok(&sub)));
	return e;
}

/* ---------------------------------------------------------------------------
 * Types
 * ------------------------------------------------------------------------- */

static gchar *
parse_path(
	Parser *p
){
	GString *s;
	gchar *first;

	first = expect_ident(p, "a name");
	if (first == NULL)
		return NULL;
	s = g_string_new(first);
	/* after a dot any word is a path component, keywords included (`a.module`) */
	while (at(p, TLW0_TOK_DOT) && tok_at(p, 1)->text != NULL &&
	       (tok_at(p, 1)->kind == TLW0_TOK_IDENT ||
	        (tok_at(p, 1)->kind >= TLW0_TOK_KW_MODULE && tok_at(p, 1)->kind <= TLW0_TOK_KW_WEAK))) {
		advance(p);
		g_string_append_c(s, '.');
		g_string_append(s, advance(p)->text);
	}
	return tlw0_arena_take(p->arena, g_string_free_and_steal(s));
}

static Tlw0TypeExpr *
parse_type(
	Parser *p
){
	Tlw0Ownership own;
	gboolean nullable;
	Tlw0Token *t;
	Tlw0TypeExpr *te;

	own = TLW0_OWN_DEFAULT;
	nullable = FALSE;
	t = tok(p);
	/* qualifiers in any order: own ?T, ?own T */
	for (;;) {
		if (accept(p, TLW0_TOK_KW_OWN))
			own = TLW0_OWN_OWN;
		else if (accept(p, TLW0_TOK_KW_BORROW))
			own = TLW0_OWN_BORROW;
		else if (accept(p, TLW0_TOK_QUESTION))
			nullable = TRUE;
		else
			break;
	}
	if (at(p, TLW0_TOK_LBRACKET)) {
		advance(p);
		te = tlw0_type_expr_new(p->arena, TLW0_TE_ARRAY, &t->loc);
		te->elem = parse_type(p);
		expect(p, TLW0_TOK_RBRACKET, "after array element type");
	} else if (at(p, TLW0_TOK_LBRACE)) {
		advance(p);
		te = tlw0_type_expr_new(p->arena, TLW0_TE_MAP, &t->loc);
		te->key = parse_type(p);
		expect(p, TLW0_TOK_COLON, "in map type");
		te->elem = parse_type(p);
		expect(p, TLW0_TOK_RBRACE, "after map type");
	} else if (at(p, TLW0_TOK_LPAREN)) {
		advance(p);
		te = tlw0_type_expr_new(p->arena, TLW0_TE_UNIT, &t->loc);
		if (!at(p, TLW0_TOK_RPAREN))
			subset_error(p, &t->loc, "a tuple type", "0.5.0");
		while (!at(p, TLW0_TOK_RPAREN) && !at(p, TLW0_TOK_EOF))
			advance(p);
		expect(p, TLW0_TOK_RPAREN, "to close `()`");
	} else if (at(p, TLW0_TOK_IDENT)) {
		te = tlw0_type_expr_new(p->arena, TLW0_TE_NAMED, &t->loc);
		te->name = parse_path(p);
	} else if (at(p, TLW0_TOK_KW_FN)) {
		subset_error(p, &t->loc, "a function type", "0.5.0");
		advance(p);
		te = tlw0_type_expr_new(p->arena, TLW0_TE_UNIT, &t->loc);
	} else {
		tlw0_diag_error(p->diag, &t->loc, "E0203", "expected a type, found %s", describe(t));
		te = tlw0_type_expr_new(p->arena, TLW0_TE_UNIT, &t->loc);
		if (!at(p, TLW0_TOK_EOF))
			advance(p);
	}
	te->own = own;
	te->nullable = nullable;
	return te;
}

/* `! GError` after a return type */
static gboolean
parse_fallible(
	Parser *p
){
	Tlw0Token *t;

	if (!at(p, TLW0_TOK_BANG))
		return FALSE;
	advance(p);
	t = tok(p);
	if (t->kind != TLW0_TOK_IDENT || strcmp(t->text, "GError") != 0) {
		tlw0_diag_error(p->diag, &t->loc, "E0203",
			"only `GError` can follow `!` in a return type, found %s", describe(t));
		if (t->kind == TLW0_TOK_IDENT)
			advance(p);
		return TRUE;
	}
	advance(p);
	return TRUE;
}

/* ---------------------------------------------------------------------------
 * Expressions
 * ------------------------------------------------------------------------- */

static GPtrArray *
parse_args(
	Parser *p
){
	GPtrArray *args;
	gboolean saved;

	args = tlw0_arena_ptr_array(p->arena);
	saved = p->no_struct;
	p->no_struct = FALSE;
	while (!at(p, TLW0_TOK_RPAREN) && !at(p, TLW0_TOK_EOF)) {
		g_ptr_array_add(args, parse_expr(p));
		if (!accept(p, TLW0_TOK_COMMA))
			break;
	}
	p->no_struct = saved;
	expect(p, TLW0_TOK_RPAREN, "to close the argument list");
	return args;
}

static Tlw0Expr *
parse_construct(
	Parser     *p,
	Tlw0Token  *name_tok,
	gchar      *name
){
	Tlw0Expr *e;
	gboolean saved;

	e = tlw0_expr_new(p->arena, TLW0_E_CONSTRUCT, &name_tok->loc);
	e->name = name;
	e->fields = tlw0_arena_ptr_array(p->arena);
	expect(p, TLW0_TOK_LBRACE, NULL);
	saved = p->no_struct;
	p->no_struct = FALSE;
	while (!at(p, TLW0_TOK_RBRACE) && !at(p, TLW0_TOK_EOF)) {
		Tlw0FieldInit *fi;
		Tlw0Token *ft;

		ft = tok(p);
		fi = TLW0_NEW(p->arena, Tlw0FieldInit);
		fi->loc = ft->loc;
		fi->name = expect_ident(p, "a field name");
		if (fi->name == NULL)
			break;
		if (accept(p, TLW0_TOK_ASSIGN)) {
			fi->value = parse_expr(p);
		} else {
			/* shorthand `Name { x }` means `Name { x = x }` */
			fi->value = tlw0_expr_new(p->arena, TLW0_E_IDENT, &ft->loc);
			fi->value->name = fi->name;
		}
		g_ptr_array_add(e->fields, fi);
		if (!accept(p, TLW0_TOK_COMMA))
			break;
	}
	p->no_struct = saved;
	expect(p, TLW0_TOK_RBRACE, "to close the constructor");
	return e;
}

static Tlw0Expr *
parse_match(
	Parser *p
){
	Tlw0Token *t;
	Tlw0Expr *e;
	gboolean saved;

	t = advance(p);
	e = tlw0_expr_new(p->arena, TLW0_E_MATCH, &t->loc);
	saved = p->no_struct;
	p->no_struct = TRUE;
	e->a = parse_expr(p);
	p->no_struct = saved;
	e->arms = tlw0_arena_ptr_array(p->arena);
	expect(p, TLW0_TOK_LBRACE, "to open the match arms");
	while (!at(p, TLW0_TOK_RBRACE) && !at(p, TLW0_TOK_EOF)) {
		Tlw0MatchArm *arm;
		guint before;

		before = p->pos;
		arm = TLW0_NEW(p->arena, Tlw0MatchArm);
		arm->loc = tok(p)->loc;
		arm->pat = parse_pattern(p);
		if (at(p, TLW0_TOK_KW_IF)) {
			advance(p);
			arm->guard = parse_expr(p);
		}
		expect(p, TLW0_TOK_FATARROW, "after the pattern");
		if (at(p, TLW0_TOK_KW_BREAK) || at(p, TLW0_TOK_KW_CONTINUE) || at(p, TLW0_TOK_KW_RETURN)) {
			/* `pat => break,` / `=> continue,` / `=> return e,`: a one-statement block */
			Tlw0Expr *blk;
			Tlw0Token *kt;
			Tlw0Stmt *js;

			kt = advance(p);
			js = tlw0_stmt_new(p->arena, kt->kind == TLW0_TOK_KW_BREAK ? TLW0_S_BREAK :
				kt->kind == TLW0_TOK_KW_CONTINUE ? TLW0_S_CONTINUE : TLW0_S_RETURN, &kt->loc);
			if (kt->kind == TLW0_TOK_KW_RETURN && !at(p, TLW0_TOK_COMMA) && !at(p, TLW0_TOK_RBRACE)) {
				saved = p->no_struct;
				p->no_struct = FALSE;
				js->expr = parse_expr(p);
				p->no_struct = saved;
			}
			blk = tlw0_expr_new(p->arena, TLW0_E_BLOCK, &kt->loc);
			blk->block = TLW0_NEW(p->arena, Tlw0Block);
			blk->block->loc = kt->loc;
			blk->block->end_loc = kt->loc;
			blk->block->stmts = tlw0_arena_ptr_array(p->arena);
			g_ptr_array_add(blk->block->stmts, js);
			arm->body = blk;
			if (!accept(p, TLW0_TOK_COMMA) && !at(p, TLW0_TOK_RBRACE))
				tlw0_diag_error(p->diag, &tok(p)->loc, "E0201",
					"expected `,` or `}` after a match arm, found %s", describe(tok(p)));
		} else if (at(p, TLW0_TOK_LBRACE)) {
			Tlw0Expr *blk;
			Tlw0Token *bt;

			bt = tok(p);
			blk = tlw0_expr_new(p->arena, TLW0_E_BLOCK, &bt->loc);
			blk->block = parse_block(p, TRUE, &blk->value);
			arm->body = blk;
			accept(p, TLW0_TOK_COMMA);
		} else {
			saved = p->no_struct;
			p->no_struct = FALSE;
			arm->body = parse_expr(p);
			p->no_struct = saved;
			if (!accept(p, TLW0_TOK_COMMA) && !at(p, TLW0_TOK_RBRACE))
				tlw0_diag_error(p->diag, &tok(p)->loc, "E0201",
					"expected `,` or `}` after a match arm, found %s", describe(tok(p)));
		}
		g_ptr_array_add(e->arms, arm);
		if (p->pos == before)
			advance(p);
	}
	expect(p, TLW0_TOK_RBRACE, "to close the match");
	return e;
}

static Tlw0Expr *
parse_inline(
	Parser *p
){
	Tlw0Token *t;
	Tlw0Expr *e;
	Tlw0Token *raw;

	t = advance(p);
	e = tlw0_expr_new(p->arena, TLW0_E_INLINE, &t->loc);
	e->lang = expect_ident(p, "an inline language (c, lua, bash)");
	e->bind_names = tlw0_arena_ptr_array(p->arena);
	expect(p, TLW0_TOK_LPAREN, "for the inline bindings");
	while (!at(p, TLW0_TOK_RPAREN) && !at(p, TLW0_TOK_EOF)) {
		Tlw0Token *bt;

		bt = tok(p);
		if (bt->kind != TLW0_TOK_IDENT) {
			tlw0_diag_error(p->diag, &bt->loc, "E0701",
				"inline block bindings must be plain names, found %s", describe(bt));
			advance(p);
		} else {
			g_ptr_array_add(e->bind_names, advance(p)->text);
		}
		if (!accept(p, TLW0_TOK_COMMA))
			break;
	}
	expect(p, TLW0_TOK_RPAREN, "to close the inline bindings");
	if (accept(p, TLW0_TOK_ARROW))
		e->type_expr = parse_type(p);
	raw = tok(p);
	if (raw->kind != TLW0_TOK_RAW_BLOCK) {
		tlw0_diag_error(p->diag, &raw->loc, "E0107", "expected the inline block body `{ ... }`");
		return e;
	}
	advance(p);
	e->raw = raw->text;
	e->raw_loc = raw->loc;
	return e;
}

static Tlw0Expr *
parse_primary(
	Parser *p
){
	Tlw0Token *t;
	Tlw0Expr *e;

	t = tok(p);
	switch (t->kind) {
	case TLW0_TOK_INT: {
		const gchar *s;
		gchar *end;

		advance(p);
		e = tlw0_expr_new(p->arena, TLW0_E_INT, &t->loc);
		s = t->text;
		if (g_str_has_prefix(s, "0x"))
			e->uval = g_ascii_strtoull(s + 2, &end, 16);
		else if (g_str_has_prefix(s, "0b"))
			e->uval = g_ascii_strtoull(s + 2, &end, 2);
		else if (g_str_has_prefix(s, "0o"))
			e->uval = g_ascii_strtoull(s + 2, &end, 8);
		else
			e->uval = g_ascii_strtoull(s, &end, 10);
		if (*end != '\0')
			tlw0_diag_error(p->diag, &t->loc, "E0105", "invalid number literal `%s`", s);
		e->ival = (gint64)e->uval;
		e->is_unsigned_lit = e->uval > (guint64)G_MAXINT64;
		return e;
	}
	case TLW0_TOK_FLOAT:
		advance(p);
		e = tlw0_expr_new(p->arena, TLW0_E_FLOAT, &t->loc);
		e->fval = g_ascii_strtod(t->text, NULL);
		return e;
	case TLW0_TOK_STRING:
		advance(p);
		return parse_string(p, t);
	case TLW0_TOK_HEREDOC:
		advance(p);
		subset_error(p, &t->loc, "a heredoc string", "0.8.0");
		return parse_string(p, t);
	case TLW0_TOK_CHAR: {
		gchar *bytes;

		advance(p);
		e = tlw0_expr_new(p->arena, TLW0_E_CHAR, &t->loc);
		bytes = tlw0_decode_escapes(p->arena, t->text, strlen(t->text), &t->loc, p->diag);
		if (strlen(t->text) == 0 || (strlen(bytes) != 1 && !(t->text[0] == '\\' && t->text[1] == '0')))
			tlw0_diag_error(p->diag, &t->loc, "E0106",
				"a character literal holds exactly one byte");
		e->ival = (guchar)bytes[0];
		return e;
	}
	case TLW0_TOK_KW_TRUE:
	case TLW0_TOK_KW_FALSE:
		advance(p);
		e = tlw0_expr_new(p->arena, TLW0_E_BOOL, &t->loc);
		e->bval = t->kind == TLW0_TOK_KW_TRUE;
		return e;
	case TLW0_TOK_KW_NONE:
		advance(p);
		return tlw0_expr_new(p->arena, TLW0_E_NONE, &t->loc);
	case TLW0_TOK_KW_SOME:
		advance(p);
		e = tlw0_expr_new(p->arena, TLW0_E_SOME, &t->loc);
		/* `some x.f()` wraps the whole postfix expression */
		e->a = parse_unary(p);
		return e;
	case TLW0_TOK_LPAREN: {
		gboolean saved;

		advance(p);
		saved = p->no_struct;
		p->no_struct = FALSE;
		if (at(p, TLW0_TOK_RPAREN)) {
			subset_error(p, &t->loc, "the unit value `()` as an expression", "0.5.0");
			advance(p);
			p->no_struct = saved;
			return tlw0_expr_new(p->arena, TLW0_E_BOOL, &t->loc);
		}
		e = parse_expr(p);
		if (at(p, TLW0_TOK_COMMA))
			subset_error(p, &t->loc, "a tuple", "0.5.0");
		while (!at(p, TLW0_TOK_RPAREN) && !at(p, TLW0_TOK_EOF))
			advance(p);
		expect(p, TLW0_TOK_RPAREN, "to close `(`");
		p->no_struct = saved;
		return e;
	}
	case TLW0_TOK_LBRACKET: {
		gboolean saved;

		advance(p);
		e = tlw0_expr_new(p->arena, TLW0_E_ARRAY, &t->loc);
		e->args = tlw0_arena_ptr_array(p->arena);
		saved = p->no_struct;
		p->no_struct = FALSE;
		while (!at(p, TLW0_TOK_RBRACKET) && !at(p, TLW0_TOK_EOF)) {
			g_ptr_array_add(e->args, parse_expr(p));
			if (!accept(p, TLW0_TOK_COMMA))
				break;
		}
		p->no_struct = saved;
		expect(p, TLW0_TOK_RBRACKET, "to close the array literal");
		return e;
	}
	case TLW0_TOK_LBRACE: {
		gboolean saved;

		advance(p);
		e = tlw0_expr_new(p->arena, TLW0_E_MAP, &t->loc);
		e->args = tlw0_arena_ptr_array(p->arena);
		e->keys = tlw0_arena_ptr_array(p->arena);
		saved = p->no_struct;
		p->no_struct = FALSE;
		while (!at(p, TLW0_TOK_RBRACE) && !at(p, TLW0_TOK_EOF)) {
			g_ptr_array_add(e->keys, parse_expr(p));
			expect(p, TLW0_TOK_COLON, "between map key and value");
			g_ptr_array_add(e->args, parse_expr(p));
			if (!accept(p, TLW0_TOK_COMMA))
				break;
		}
		p->no_struct = saved;
		expect(p, TLW0_TOK_RBRACE, "to close the map literal");
		return e;
	}
	case TLW0_TOK_KW_MATCH:
		return parse_match(p);
	case TLW0_TOK_KW_INLINE:
		return parse_inline(p);
	case TLW0_TOK_IDENT:
		advance(p);
		if (is_upper_ident(t->text) && at(p, TLW0_TOK_LBRACE) && !p->no_struct)
			return parse_construct(p, t, t->text);
		/* Type.Variant { ... } */
		if (is_upper_ident(t->text) && at(p, TLW0_TOK_DOT) &&
		    tok_at(p, 1)->kind == TLW0_TOK_IDENT && is_upper_ident(tok_at(p, 1)->text) &&
		    tok_at(p, 2)->kind == TLW0_TOK_LBRACE && !p->no_struct) {
			gchar *name;

			advance(p);
			name = tlw0_arena_take(p->arena, g_strdup_printf("%s.%s", t->text, advance(p)->text));
			return parse_construct(p, t, name);
		}
		e = tlw0_expr_new(p->arena, TLW0_E_IDENT, &t->loc);
		e->name = t->text;
		return e;
	case TLW0_TOK_UNDERSCORE:
		advance(p);
		subset_error(p, &t->loc, "partial application with `_`", "0.5.0");
		skip_expr_tail(p);
		return tlw0_expr_new(p->arena, TLW0_E_BOOL, &t->loc);
	case TLW0_TOK_BACKSLASH:
		advance(p);
		subset_error(p, &t->loc, "a lambda", "0.5.0");
		skip_expr_tail(p);
		return tlw0_expr_new(p->arena, TLW0_E_BOOL, &t->loc);
	case TLW0_TOK_DOLLARPAREN:
		/* skip from the `$(` itself, so its `)` closes the skipped part */
		subset_error(p, &t->loc, "command substitution `$(...)`", "0.8.0");
		skip_expr_tail(p);
		return tlw0_expr_new(p->arena, TLW0_E_BOOL, &t->loc);
	case TLW0_TOK_KW_AWAIT:
		advance(p);
		subset_error(p, &t->loc, "`await`", "0.7.0");
		return parse_primary(p);
	case TLW0_TOK_KW_MOVE:
		advance(p);
		subset_error(p, &t->loc, "`move`", "0.4.0");
		return parse_primary(p);
	case TLW0_TOK_DOT:
		advance(p);
		subset_error(p, &t->loc, "enum shorthand `.name`", "0.3.0");
		if (at(p, TLW0_TOK_IDENT))
			advance(p);
		return tlw0_expr_new(p->arena, TLW0_E_BOOL, &t->loc);
	default:
		if (p->err_at == 0 || t->loc.offset + 1 > p->err_at) {
			p->err_at = t->loc.offset + 1;
			tlw0_diag_error(p->diag, &t->loc, "E0202", "expected an expression, found %s", describe(t));
		}
		if (!at(p, TLW0_TOK_EOF) && !at(p, TLW0_TOK_SEMI) && !at(p, TLW0_TOK_RBRACE))
			advance(p);
		return tlw0_expr_new(p->arena, TLW0_E_BOOL, &t->loc);
	}
}

static Tlw0Expr *
parse_postfix(
	Parser *p
){
	Tlw0Expr *e;

	e = parse_primary(p);
	for (;;) {
		Tlw0Token *t;

		t = tok(p);
		if (t->kind == TLW0_TOK_LPAREN) {
			Tlw0Expr *call;

			advance(p);
			call = tlw0_expr_new(p->arena, TLW0_E_CALL, &t->loc);
			call->loc = e->loc;
			call->a = e;
			call->args = parse_args(p);
			e = call;
		} else if (t->kind == TLW0_TOK_DOT) {
			Tlw0Expr *f;
			Tlw0Token *nt;

			advance(p);
			nt = tok(p);
			f = tlw0_expr_new(p->arena, TLW0_E_FIELD, &nt->loc);
			f->a = e;
			if (nt->kind == TLW0_TOK_INT) {
				subset_error(p, &nt->loc, "tuple field access", "0.5.0");
				advance(p);
				f->name = nt->text;
			} else {
				f->name = expect_ident(p, "a field or method name");
			}
			e = f;
		} else if (t->kind == TLW0_TOK_LBRACKET) {
			Tlw0Expr *ix;
			gboolean saved;

			advance(p);
			saved = p->no_struct;
			p->no_struct = FALSE;
			ix = tlw0_expr_new(p->arena, TLW0_E_INDEX, &t->loc);
			ix->a = e;
			if (at(p, TLW0_TOK_DOTDOT)) {
				/* [..j] */
				advance(p);
				ix->kind = TLW0_E_SLICE;
				ix->b = tlw0_expr_new(p->arena, TLW0_E_INT, &t->loc);
				ix->c = parse_expr(p);
			} else {
				ix->b = parse_expr(p);
				if (accept(p, TLW0_TOK_DOTDOT)) {
					ix->kind = TLW0_E_SLICE;
					if (!at(p, TLW0_TOK_RBRACKET))
						ix->c = parse_expr(p);
				}
			}
			p->no_struct = saved;
			expect(p, TLW0_TOK_RBRACKET, "to close the index");
			e = ix;
		} else if (t->kind == TLW0_TOK_QUESTION) {
			Tlw0Expr *tr;

			advance(p);
			tr = tlw0_expr_new(p->arena, TLW0_E_TRY, &t->loc);
			tr->a = e;
			e = tr;
		} else {
			return e;
		}
	}
}

static Tlw0Expr *
parse_unary(
	Parser *p
){
	Tlw0Token *t;
	Tlw0Expr *e;

	t = tok(p);
	if (t->kind == TLW0_TOK_MINUS || t->kind == TLW0_TOK_BANG || t->kind == TLW0_TOK_TILDE) {
		advance(p);
		/* fold `-5` into a literal so i64::MIN is expressible */
		if (t->kind == TLW0_TOK_MINUS && at(p, TLW0_TOK_INT)) {
			e = parse_postfix(p);
			if (e->kind == TLW0_E_INT) {
				e->ival = -(gint64)e->uval;
				e->is_unsigned_lit = FALSE;
				e->loc = t->loc;
				return e;
			}
		} else if (t->kind == TLW0_TOK_MINUS && at(p, TLW0_TOK_FLOAT)) {
			e = parse_postfix(p);
			if (e->kind == TLW0_E_FLOAT) {
				e->fval = -e->fval;
				e->loc = t->loc;
				return e;
			}
		} else {
			e = parse_unary(p);
		}
		{
			Tlw0Expr *u;

			u = tlw0_expr_new(p->arena, TLW0_E_UNARY, &t->loc);
			u->op = t->kind == TLW0_TOK_MINUS ? TLW0_OP_NEG :
			        t->kind == TLW0_TOK_BANG ? TLW0_OP_NOT : TLW0_OP_BITNOT;
			u->a = e;
			return u;
		}
	}
	e = parse_postfix(p);
	/* `e as T` and `e is Variant` bind tighter than binary operators */
	for (;;) {
		Tlw0Token *k;

		k = tok(p);
		if (k->kind == TLW0_TOK_KW_AS) {
			Tlw0Expr *c;

			advance(p);
			c = tlw0_expr_new(p->arena, TLW0_E_CAST, &k->loc);
			c->a = e;
			c->type_expr = parse_type(p);
			e = c;
		} else if (k->kind == TLW0_TOK_KW_IS) {
			Tlw0Expr *is;

			advance(p);
			is = tlw0_expr_new(p->arena, TLW0_E_IS, &k->loc);
			is->a = e;
			is->name = parse_path(p);
			e = is;
		} else {
			return e;
		}
	}
}

typedef struct
{
	Tlw0TokKind tk;
	Tlw0Op      op;
	gint        prec;
} BinOp;

static const BinOp binops[] = {
	{ TLW0_TOK_PIPEPIPE, TLW0_OP_OR, 2 },
	{ TLW0_TOK_AMPAMP, TLW0_OP_AND, 3 },
	{ TLW0_TOK_EQ, TLW0_OP_EQ, 4 },
	{ TLW0_TOK_NE, TLW0_OP_NE, 4 },
	{ TLW0_TOK_LT, TLW0_OP_LT, 4 },
	{ TLW0_TOK_LE, TLW0_OP_LE, 4 },
	{ TLW0_TOK_GT, TLW0_OP_GT, 4 },
	{ TLW0_TOK_GE, TLW0_OP_GE, 4 },
	{ TLW0_TOK_PIPE, TLW0_OP_BITOR, 5 },
	{ TLW0_TOK_CARET, TLW0_OP_BITXOR, 6 },
	{ TLW0_TOK_AMP, TLW0_OP_BITAND, 7 },
	{ TLW0_TOK_SHL, TLW0_OP_SHL, 8 },
	{ TLW0_TOK_SHR, TLW0_OP_SHR, 8 },
	{ TLW0_TOK_PLUS, TLW0_OP_ADD, 9 },
	{ TLW0_TOK_MINUS, TLW0_OP_SUB, 9 },
	{ TLW0_TOK_STAR, TLW0_OP_MUL, 10 },
	{ TLW0_TOK_SLASH, TLW0_OP_DIV, 10 },
	{ TLW0_TOK_PERCENT, TLW0_OP_MOD, 10 },
};

static const BinOp *
find_binop(
	Tlw0TokKind tk
){
	gsize i;

	for (i = 0; i < G_N_ELEMENTS(binops); i++)
		if (binops[i].tk == tk)
			return &binops[i];
	return NULL;
}

static Tlw0Expr *
parse_binary(
	Parser *p,
	gint    min_prec
){
	Tlw0Expr *lhs;

	lhs = parse_unary(p);
	for (;;) {
		const BinOp *bo;
		Tlw0Token *t;
		Tlw0Expr *rhs;
		Tlw0Expr *b;

		t = tok(p);
		if (t->kind == TLW0_TOK_PIPEGT) {
			subset_error(p, &t->loc, "the pipeline operator `|>`", "0.5.0");
			advance(p);
			continue;
		}
		bo = find_binop(t->kind);
		if (bo == NULL || bo->prec < min_prec)
			return lhs;
		advance(p);
		/* comparisons are non-associative: parse the rhs one level up */
		rhs = parse_binary(p, bo->prec + 1);
		b = tlw0_expr_new(p->arena, TLW0_E_BINARY, &t->loc);
		b->op = bo->op;
		b->a = lhs;
		b->b = rhs;
		lhs = b;
	}
}

static Tlw0Expr *
parse_expr(
	Parser *p
){
	Tlw0Expr *lhs;

	lhs = parse_binary(p, 2);
	/* `??` is the loosest operator and right-associative */
	if (at(p, TLW0_TOK_QQ)) {
		Tlw0Token *t;
		Tlw0Expr *c;

		t = advance(p);
		c = tlw0_expr_new(p->arena, TLW0_E_COALESCE, &t->loc);
		c->a = lhs;
		c->b = parse_expr(p);
		return c;
	}
	return lhs;
}

/* ---------------------------------------------------------------------------
 * Patterns
 * ------------------------------------------------------------------------- */

static Tlw0Pattern *
parse_pattern(
	Parser *p
){
	Tlw0Token *t;
	Tlw0Pattern *pat;

	t = tok(p);
	switch (t->kind) {
	case TLW0_TOK_UNDERSCORE:
		advance(p);
		return tlw0_pattern_new(p->arena, TLW0_P_WILD, &t->loc);
	case TLW0_TOK_INT:
	case TLW0_TOK_MINUS: {
		gboolean neg;

		neg = accept(p, TLW0_TOK_MINUS);
		t = tok(p);
		pat = tlw0_pattern_new(p->arena, TLW0_P_INT, &t->loc);
		if (expect(p, TLW0_TOK_INT, "in the pattern") != NULL)
			pat->ival = (gint64)g_ascii_strtoull(t->text, NULL, 0);
		if (g_str_has_prefix(t->text != NULL ? t->text : "", "0x"))
			pat->ival = (gint64)g_ascii_strtoull(t->text + 2, NULL, 16);
		if (neg)
			pat->ival = -pat->ival;
		return pat;
	}
	case TLW0_TOK_STRING: {
		Tlw0Expr *s;
		Tlw0StrPart *part;

		advance(p);
		s = parse_string(p, t);
		pat = tlw0_pattern_new(p->arena, TLW0_P_STRING, &t->loc);
		pat->sval = tlw0_arena_strdup(p->arena, "");
		if (s->parts->len == 1) {
			part = g_ptr_array_index(s->parts, 0);
			if (part->expr != NULL)
				tlw0_diag_error(p->diag, &t->loc, "E0204", "a string pattern cannot interpolate");
			else
				pat->sval = part->text;
		} else if (s->parts->len > 1) {
			tlw0_diag_error(p->diag, &t->loc, "E0204", "a string pattern cannot interpolate");
		}
		return pat;
	}
	case TLW0_TOK_CHAR: {
		Tlw0Expr *c;

		c = parse_primary(p);
		pat = tlw0_pattern_new(p->arena, TLW0_P_CHAR, &t->loc);
		pat->ival = c->ival;
		return pat;
	}
	case TLW0_TOK_KW_TRUE:
	case TLW0_TOK_KW_FALSE:
		advance(p);
		pat = tlw0_pattern_new(p->arena, TLW0_P_BOOL, &t->loc);
		pat->bval = t->kind == TLW0_TOK_KW_TRUE;
		return pat;
	case TLW0_TOK_KW_NONE:
		advance(p);
		return tlw0_pattern_new(p->arena, TLW0_P_NONE, &t->loc);
	case TLW0_TOK_KW_SOME:
		advance(p);
		pat = tlw0_pattern_new(p->arena, TLW0_P_SOME, &t->loc);
		pat->sub = parse_pattern(p);
		return pat;
	case TLW0_TOK_DOT:
		advance(p);
		subset_error(p, &t->loc, "enum shorthand patterns `.name`", "0.3.0");
		if (at(p, TLW0_TOK_IDENT))
			advance(p);
		return tlw0_pattern_new(p->arena, TLW0_P_WILD, &t->loc);
	case TLW0_TOK_IDENT:
		/* ok v / err e: contextual words */
		if ((strcmp(t->text, "ok") == 0 || strcmp(t->text, "err") == 0) &&
		    tok_at(p, 1)->kind != TLW0_TOK_FATARROW && tok_at(p, 1)->kind != TLW0_TOK_KW_IF &&
		    tok_at(p, 1)->kind != TLW0_TOK_COMMA) {
			gboolean is_ok;

			is_ok = strcmp(t->text, "ok") == 0;
			advance(p);
			pat = tlw0_pattern_new(p->arena, is_ok ? TLW0_P_OK : TLW0_P_ERR, &t->loc);
			pat->sub = parse_pattern(p);
			return pat;
		}
		if (strcmp(t->text, "ok") == 0 && (tok_at(p, 1)->kind == TLW0_TOK_FATARROW)) {
			advance(p);
			pat = tlw0_pattern_new(p->arena, TLW0_P_OK, &t->loc);
			pat->sub = tlw0_pattern_new(p->arena, TLW0_P_WILD, &t->loc);
			return pat;
		}
		if (is_upper_ident(t->text)) {
			pat = tlw0_pattern_new(p->arena, TLW0_P_VARIANT, &t->loc);
			pat->name = parse_path(p);
			pat->fields = tlw0_arena_ptr_array(p->arena);
			if (accept(p, TLW0_TOK_LBRACE)) {
				while (!at(p, TLW0_TOK_RBRACE) && !at(p, TLW0_TOK_EOF)) {
					Tlw0FieldPat *fp;
					Tlw0Token *ft;

					if (accept(p, TLW0_TOK_DOTDOT))
						break;
					ft = tok(p);
					fp = TLW0_NEW(p->arena, Tlw0FieldPat);
					fp->loc = ft->loc;
					fp->name = expect_ident(p, "a field name");
					if (fp->name == NULL)
						break;
					if (accept(p, TLW0_TOK_ASSIGN) || accept(p, TLW0_TOK_COLON))
						fp->pat = parse_pattern(p);
					g_ptr_array_add(pat->fields, fp);
					if (!accept(p, TLW0_TOK_COMMA))
						break;
				}
				expect(p, TLW0_TOK_RBRACE, "to close the variant pattern");
			}
			return pat;
		}
		advance(p);
		pat = tlw0_pattern_new(p->arena, TLW0_P_BIND, &t->loc);
		pat->name = t->text;
		return pat;
	default:
		tlw0_diag_error(p->diag, &t->loc, "E0204", "expected a pattern, found %s", describe(t));
		if (!at(p, TLW0_TOK_EOF))
			advance(p);
		return tlw0_pattern_new(p->arena, TLW0_P_WILD, &t->loc);
	}
}

/* ---------------------------------------------------------------------------
 * Statements
 * ------------------------------------------------------------------------- */

static gboolean
is_block_like(
	Tlw0Expr   *e
){
	return e->kind == TLW0_E_MATCH || e->kind == TLW0_E_INLINE;
}

static Tlw0Stmt *parse_stmt(Parser *p, gboolean arm_mode, Tlw0Expr **out_value, gboolean *done);

static Tlw0Stmt *
parse_if(
	Parser *p
){
	Tlw0Token *t;
	Tlw0Stmt *s;
	gboolean saved;

	t = advance(p);
	s = tlw0_stmt_new(p->arena, TLW0_S_IF, &t->loc);
	saved = p->no_struct;
	p->no_struct = TRUE;
	s->expr = parse_expr(p);
	p->no_struct = saved;
	s->body = parse_block(p, FALSE, NULL);
	if (accept(p, TLW0_TOK_KW_ELSE)) {
		if (at(p, TLW0_TOK_KW_IF)) {
			s->else_ = parse_if(p);
		} else {
			Tlw0Stmt *b;

			b = tlw0_stmt_new(p->arena, TLW0_S_BLOCK, &tok(p)->loc);
			b->body = parse_block(p, FALSE, NULL);
			s->else_ = b;
		}
	}
	return s;
}

static Tlw0Stmt *
parse_stmt(
	Parser     *p,
	gboolean    arm_mode,
	Tlw0Expr  **out_value,
	gboolean   *done
){
	Tlw0Token *t;
	Tlw0Stmt *s;
	gboolean saved;

	t = tok(p);
	*done = FALSE;
	switch (t->kind) {
	case TLW0_TOK_KW_LET:
	case TLW0_TOK_KW_VAR:
		advance(p);
		s = tlw0_stmt_new(p->arena, TLW0_S_LET, &t->loc);
		s->mutable_ = t->kind == TLW0_TOK_KW_VAR;
		if (at(p, TLW0_TOK_LPAREN)) {
			subset_error(p, &tok(p)->loc, "tuple destructuring", "0.5.0");
			while (!at(p, TLW0_TOK_ASSIGN) && !at(p, TLW0_TOK_EOF))
				advance(p);
			s->name = tlw0_arena_strdup(p->arena, "_");
		} else {
			s->name = expect_ident(p, "a binding name");
		}
		if (accept(p, TLW0_TOK_COLON))
			s->type_expr = parse_type(p);
		expect(p, TLW0_TOK_ASSIGN, "(every binding needs an initializer)");
		s->expr = parse_expr(p);
		expect(p, TLW0_TOK_SEMI, "after the binding");
		return s;
	case TLW0_TOK_KW_RETURN:
		advance(p);
		s = tlw0_stmt_new(p->arena, TLW0_S_RETURN, &t->loc);
		if (!at(p, TLW0_TOK_SEMI) && !at(p, TLW0_TOK_RBRACE))
			s->expr = parse_expr(p);
		if (!accept(p, TLW0_TOK_SEMI) && !at(p, TLW0_TOK_RBRACE))
			expect(p, TLW0_TOK_SEMI, "after return");
		return s;
	case TLW0_TOK_KW_BREAK:
	case TLW0_TOK_KW_CONTINUE:
		advance(p);
		s = tlw0_stmt_new(p->arena, t->kind == TLW0_TOK_KW_BREAK ? TLW0_S_BREAK : TLW0_S_CONTINUE, &t->loc);
		if (!accept(p, TLW0_TOK_SEMI) && !at(p, TLW0_TOK_RBRACE))
			expect(p, TLW0_TOK_SEMI, NULL);
		return s;
	case TLW0_TOK_KW_IF:
		return parse_if(p);
	case TLW0_TOK_KW_WHILE:
		advance(p);
		s = tlw0_stmt_new(p->arena, TLW0_S_WHILE, &t->loc);
		saved = p->no_struct;
		p->no_struct = TRUE;
		s->expr = parse_expr(p);
		p->no_struct = saved;
		s->body = parse_block(p, FALSE, NULL);
		return s;
	case TLW0_TOK_KW_FOR:
		advance(p);
		s = tlw0_stmt_new(p->arena, TLW0_S_FOR, &t->loc);
		s->name = expect_ident(p, "a loop variable");
		if (accept(p, TLW0_TOK_COMMA))
			s->name2 = expect_ident(p, "a second loop variable");
		expect(p, TLW0_TOK_KW_IN, "in a for loop");
		saved = p->no_struct;
		p->no_struct = TRUE;
		s->expr = parse_expr(p);
		if (accept(p, TLW0_TOK_DOTDOT)) {
			s->range = TRUE;
			s->expr2 = parse_expr(p);
		}
		p->no_struct = saved;
		s->body = parse_block(p, FALSE, NULL);
		return s;
	case TLW0_TOK_LBRACE:
		s = tlw0_stmt_new(p->arena, TLW0_S_BLOCK, &t->loc);
		s->body = parse_block(p, FALSE, NULL);
		return s;
	default:
		break;
	}

	/* expression or assignment */
	{
		Tlw0Expr *e;
		Tlw0Token *op;

		e = parse_expr(p);
		op = tok(p);
		if (op->kind == TLW0_TOK_ASSIGN || op->kind == TLW0_TOK_PLUSEQ ||
		    op->kind == TLW0_TOK_MINUSEQ || op->kind == TLW0_TOK_STAREQ ||
		    op->kind == TLW0_TOK_SLASHEQ || op->kind == TLW0_TOK_PERCENTEQ) {
			advance(p);
			s = tlw0_stmt_new(p->arena, TLW0_S_ASSIGN, &op->loc);
			s->expr2 = e;
			s->compound = op->kind != TLW0_TOK_ASSIGN;
			s->op = op->kind == TLW0_TOK_PLUSEQ ? TLW0_OP_ADD :
			        op->kind == TLW0_TOK_MINUSEQ ? TLW0_OP_SUB :
			        op->kind == TLW0_TOK_STAREQ ? TLW0_OP_MUL :
			        op->kind == TLW0_TOK_SLASHEQ ? TLW0_OP_DIV : TLW0_OP_MOD;
			s->expr = parse_expr(p);
			if (e->kind != TLW0_E_IDENT && e->kind != TLW0_E_FIELD && e->kind != TLW0_E_INDEX)
				tlw0_diag_error(p->diag, &op->loc, "E0207",
					"can only assign to a name, a field or an index");
			expect(p, TLW0_TOK_SEMI, "after the assignment");
			return s;
		}
		s = tlw0_stmt_new(p->arena, TLW0_S_EXPR, &e->loc);
		s->expr = e;
		if (accept(p, TLW0_TOK_SEMI))
			return s;
		if (at(p, TLW0_TOK_RBRACE) && arm_mode && out_value != NULL) {
			/* trailing expression: the block's value */
			*out_value = e;
			*done = TRUE;
			return NULL;
		}
		if (is_block_like(e))
			return s;
		if (at(p, TLW0_TOK_RBRACE)) {
			/* lenient: a final expression statement may omit its `;` */
			return s;
		}
		expect(p, TLW0_TOK_SEMI, "after the expression");
		return s;
	}
}

static Tlw0Block *
parse_block(
	Parser     *p,
	gboolean    arm_mode,
	Tlw0Expr  **out_value
){
	Tlw0Block *b;
	Tlw0Token *t;

	t = tok(p);
	b = TLW0_NEW(p->arena, Tlw0Block);
	b->loc = t->loc;
	b->stmts = tlw0_arena_ptr_array(p->arena);
	if (out_value != NULL)
		*out_value = NULL;
	if (expect(p, TLW0_TOK_LBRACE, "to open a block") == NULL)
		return b;
	while (!at(p, TLW0_TOK_RBRACE) && !at(p, TLW0_TOK_EOF)) {
		Tlw0Stmt *s;
		gboolean done;
		guint before;

		before = p->pos;
		s = parse_stmt(p, arm_mode, out_value, &done);
		if (done)
			break;
		if (s != NULL)
			g_ptr_array_add(b->stmts, s);
		if (p->pos == before)
			advance(p);
	}
	b->end_loc = tok(p)->loc;
	expect(p, TLW0_TOK_RBRACE, "to close the block");
	return b;
}

/* ---------------------------------------------------------------------------
 * Items
 * ------------------------------------------------------------------------- */

static GPtrArray *
parse_params(
	Parser *p
){
	GPtrArray *params;

	params = tlw0_arena_ptr_array(p->arena);
	expect(p, TLW0_TOK_LPAREN, "to open the parameter list");
	while (!at(p, TLW0_TOK_RPAREN) && !at(p, TLW0_TOK_EOF)) {
		Tlw0Param *prm;
		Tlw0Token *t;

		t = tok(p);
		prm = TLW0_NEW(p->arena, Tlw0Param);
		prm->loc = t->loc;
		prm->name = expect_ident(p, "a parameter name");
		if (prm->name == NULL)
			break;
		expect(p, TLW0_TOK_COLON, "after the parameter name");
		prm->type_expr = parse_type(p);
		g_ptr_array_add(params, prm);
		if (!accept(p, TLW0_TOK_COMMA))
			break;
	}
	expect(p, TLW0_TOK_RPAREN, "to close the parameter list");
	return params;
}

/* body := block | '=' expr ';'? : an expression body becomes `{ return e; }` */
static Tlw0Block *
parse_fn_body(
	Parser *p
){
	Tlw0Block *b;
	Tlw0Token *t;
	Tlw0Stmt *ret;

	if (at(p, TLW0_TOK_LBRACE))
		return parse_block(p, FALSE, NULL);
	t = tok(p);
	if (expect(p, TLW0_TOK_ASSIGN, "or `{` to start the function body") == NULL)
		return NULL;
	b = TLW0_NEW(p->arena, Tlw0Block);
	b->loc = t->loc;
	b->end_loc = t->loc;
	b->stmts = tlw0_arena_ptr_array(p->arena);
	ret = tlw0_stmt_new(p->arena, TLW0_S_RETURN, &t->loc);
	ret->expr = parse_expr(p);
	ret->loc = ret->expr->loc;
	g_ptr_array_add(b->stmts, ret);
	if (at(p, TLW0_TOK_IDENT) && strcmp(tok(p)->text, "where") == 0)
		subset_error(p, &tok(p)->loc, "`where` bindings", "0.5.0");
	accept(p, TLW0_TOK_SEMI);
	return b;
}

static Tlw0Item *
parse_fn(
	Parser *p
){
	Tlw0Token *t;
	Tlw0Item *it;

	t = advance(p);
	it = tlw0_item_new(p->arena, TLW0_I_FN, &t->loc);
	it->loc = tok(p)->loc;
	it->name = expect_ident(p, "a function name");
	it->params = parse_params(p);
	if (accept(p, TLW0_TOK_ARROW))
		it->ret = parse_type(p);
	it->fallible = parse_fallible(p);
	it->body = parse_fn_body(p);
	return it;
}

/* name :: A -> B -> R ! GError */
static void
parse_signature(
	Parser *p
){
	Tlw0Token *t;
	SigInfo *sig;
	GPtrArray *types;
	guint i;

	t = advance(p);
	advance(p); /* :: */
	sig = TLW0_NEW(p->arena, SigInfo);
	sig->name = t->text;
	sig->loc = t->loc;
	types = tlw0_arena_ptr_array(p->arena);
	/* typeclass constraints `C a =>` are stage 2 */
	if (at(p, TLW0_TOK_IDENT) && tok_at(p, 1)->kind == TLW0_TOK_IDENT &&
	    tok_at(p, 2)->kind == TLW0_TOK_FATARROW) {
		subset_error(p, &tok(p)->loc, "typeclass constraints", "0.6.0");
		advance(p);
		advance(p);
		advance(p);
	}
	g_ptr_array_add(types, parse_type(p));
	while (accept(p, TLW0_TOK_ARROW))
		g_ptr_array_add(types, parse_type(p));
	sig->fallible = parse_fallible(p);
	sig->types = tlw0_arena_ptr_array(p->arena);
	if (types->len == 1) {
		/* `f :: ()` : no parameters, unit result */
		sig->ret = g_ptr_array_index(types, 0);
	} else {
		for (i = 0; i + 1 < types->len; i++) {
			Tlw0TypeExpr *te;

			te = g_ptr_array_index(types, i);
			/* `() -> R`: a lone unit parameter means no parameters */
			if (te->kind == TLW0_TE_UNIT && types->len == 2)
				continue;
			g_ptr_array_add(sig->types, te);
		}
		sig->ret = g_ptr_array_index(types, types->len - 1);
	}
	if (sig->ret != NULL && sig->ret->kind == TLW0_TE_UNIT)
		sig->ret = NULL;
	if (g_hash_table_contains(p->sigs, sig->name))
		tlw0_diag_error(p->diag, &t->loc, "E0304", "duplicate signature for `%s`", sig->name);
	g_hash_table_insert(p->sigs, sig->name, sig);
	accept(p, TLW0_TOK_SEMI);
}

/* name(a, b) body : the definition of a pending signature */
static Tlw0Item *
parse_definition(
	Parser *p
){
	Tlw0Token *t;
	SigInfo *sig;
	Tlw0Item *it;
	GPtrArray *names;
	guint i;

	t = advance(p);
	sig = g_hash_table_lookup(p->sigs, t->text);
	names = tlw0_arena_ptr_array(p->arena);
	expect(p, TLW0_TOK_LPAREN, NULL);
	while (!at(p, TLW0_TOK_RPAREN) && !at(p, TLW0_TOK_EOF)) {
		Tlw0Token *nt;

		nt = tok(p);
		if (nt->kind == TLW0_TOK_IDENT && !is_upper_ident(nt->text)) {
			advance(p);
			g_ptr_array_add(names, nt);
		} else {
			subset_error(p, &nt->loc, "clause definitions with patterns", "0.5.0");
			/* skip one argument */
			while (!at(p, TLW0_TOK_COMMA) && !at(p, TLW0_TOK_RPAREN) && !at(p, TLW0_TOK_EOF)) {
				if (at(p, TLW0_TOK_LBRACE)) {
					while (!at(p, TLW0_TOK_RBRACE) && !at(p, TLW0_TOK_EOF))
						advance(p);
				}
				advance(p);
			}
			g_ptr_array_add(names, nt);
		}
		if (!accept(p, TLW0_TOK_COMMA))
			break;
	}
	expect(p, TLW0_TOK_RPAREN, NULL);
	it = tlw0_item_new(p->arena, TLW0_I_FN, &t->loc);
	it->name = t->text;
	it->from_sig = TRUE;
	it->params = tlw0_arena_ptr_array(p->arena);
	if (at(p, TLW0_TOK_PIPE))
		subset_error(p, &tok(p)->loc, "guards", "0.5.0");
	it->body = parse_fn_body(p);
	if (sig == NULL) {
		tlw0_diag_error(p->diag, &t->loc, "E0206",
			"`%s(...)` defines a function with no `%s :: ...` signature before it",
			t->text, t->text);
		return it;
	}
	if (sig->used) {
		subset_error(p, &t->loc, "multiple clauses for one function", "0.5.0");
		return NULL;
	}
	sig->used = TRUE;
	if (sig->types->len != names->len) {
		tlw0_diag_error(p->diag, &t->loc, "E0206",
			"`%s` takes %u parameter%s by its signature but the definition names %u",
			t->text, sig->types->len, sig->types->len == 1 ? "" : "s", names->len);
	}
	for (i = 0; i < names->len && i < sig->types->len; i++) {
		Tlw0Param *prm;
		Tlw0Token *nt;

		nt = g_ptr_array_index(names, i);
		prm = TLW0_NEW(p->arena, Tlw0Param);
		prm->loc = nt->loc;
		prm->name = nt->text;
		prm->type_expr = g_ptr_array_index(sig->types, i);
		g_ptr_array_add(it->params, prm);
	}
	it->ret = sig->ret;
	it->fallible = sig->fallible;
	return it;
}

static GPtrArray *
parse_fields(
	Parser *p
){
	GPtrArray *fields;

	fields = tlw0_arena_ptr_array(p->arena);
	expect(p, TLW0_TOK_LBRACE, "to open the field list");
	while (!at(p, TLW0_TOK_RBRACE) && !at(p, TLW0_TOK_EOF)) {
		Tlw0Field *f;
		Tlw0Token *t;

		t = tok(p);
		if (t->kind == TLW0_TOK_AT) {
			subset_error(p, &t->loc, "field attributes (@prop, @signal)", "0.6.0");
			advance(p);
			if (at(p, TLW0_TOK_IDENT))
				advance(p);
			continue;
		}
		f = TLW0_NEW(p->arena, Tlw0Field);
		f->loc = t->loc;
		f->name = expect_ident(p, "a field name");
		if (f->name == NULL) {
			advance(p);
			continue;
		}
		expect(p, TLW0_TOK_COLON, "after the field name");
		f->type_expr = parse_type(p);
		g_ptr_array_add(fields, f);
		if (!accept(p, TLW0_TOK_COMMA) && !accept(p, TLW0_TOK_SEMI))
			break;
	}
	expect(p, TLW0_TOK_RBRACE, "to close the field list");
	return fields;
}

static Tlw0Item *
parse_sum(
	Parser *p
){
	Tlw0Token *t;
	Tlw0Item *it;
	guint i;

	t = advance(p);
	it = tlw0_item_new(p->arena, TLW0_I_SUM, &t->loc);
	it->loc = tok(p)->loc;
	it->name = expect_ident(p, "a type name");
	it->variants = tlw0_arena_ptr_array(p->arena);
	if (at(p, TLW0_TOK_LT))
		subset_error(p, &tok(p)->loc, "generic type parameters", "0.5.0");
	expect(p, TLW0_TOK_ASSIGN, "after the type name");
	accept(p, TLW0_TOK_PIPE);
	do {
		Tlw0Variant *v;
		Tlw0Token *vt;

		vt = tok(p);
		v = TLW0_NEW(p->arena, Tlw0Variant);
		v->loc = vt->loc;
		v->name = expect_ident(p, "a variant name");
		if (v->name == NULL)
			break;
		if (!is_upper_ident(v->name))
			tlw0_diag_error(p->diag, &vt->loc, "E0201",
				"variant names start with an upper-case letter: `%s`", v->name);
		if (at(p, TLW0_TOK_LBRACE))
			v->fields = parse_fields(p);
		else
			v->fields = tlw0_arena_ptr_array(p->arena);
		g_ptr_array_add(it->variants, v);
	} while (accept(p, TLW0_TOK_PIPE));
	accept(p, TLW0_TOK_SEMI);
	it->is_enum = TRUE;
	for (i = 0; i < it->variants->len; i++)
		if (((Tlw0Variant *)g_ptr_array_index(it->variants, i))->fields->len > 0)
			it->is_enum = FALSE;
	return it;
}

static Tlw0Item *
parse_extern(
	Parser *p
){
	Tlw0Token *t;
	Tlw0Item *it;

	t = advance(p);
	if (at_ident(p, "include")) {
		Tlw0Token *s;

		advance(p);
		it = tlw0_item_new(p->arena, TLW0_I_INCLUDE, &t->loc);
		s = expect(p, TLW0_TOK_STRING, "naming the C header");
		it->cname = s != NULL ? s->text : tlw0_arena_strdup(p->arena, "glib.h");
		it->name = tlw0_arena_strdup(p->arena, "");
		accept(p, TLW0_TOK_SEMI);
		return it;
	}
	if (at(p, TLW0_TOK_KW_TYPE)) {
		Tlw0Token *s;

		advance(p);
		it = tlw0_item_new(p->arena, TLW0_I_EXTERN_TYPE, &t->loc);
		it->loc = tok(p)->loc;
		it->name = expect_ident(p, "a type name");
		expect(p, TLW0_TOK_ASSIGN, "before the C type name");
		s = expect(p, TLW0_TOK_STRING, "naming the C type");
		it->cname = s != NULL ? s->text : tlw0_arena_strdup(p->arena, "void");
		if (at_ident(p, "free")) {
			advance(p);
			s = expect(p, TLW0_TOK_STRING, "naming the C free function");
			it->free_fn = s != NULL ? s->text : NULL;
		}
		accept(p, TLW0_TOK_SEMI);
		return it;
	}
	expect(p, TLW0_TOK_KW_FN, "or `type` after extern");
	it = tlw0_item_new(p->arena, TLW0_I_EXTERN_FN, &t->loc);
	it->loc = tok(p)->loc;
	it->name = expect_ident(p, "a function name");
	it->params = parse_params(p);
	if (accept(p, TLW0_TOK_ARROW))
		it->ret = parse_type(p);
	it->fallible = parse_fallible(p);
	it->cname = it->name;
	if (accept(p, TLW0_TOK_ASSIGN)) {
		Tlw0Token *s;

		s = expect(p, TLW0_TOK_STRING, "naming the C function");
		if (s != NULL)
			it->cname = s->text;
	}
	accept(p, TLW0_TOK_SEMI);
	return it;
}

static Tlw0Item *
parse_const(
	Parser *p
){
	Tlw0Token *t;
	Tlw0Item *it;

	t = advance(p);
	if (t->kind == TLW0_TOK_KW_VAR)
		tlw0_diag_error(p->diag, &t->loc, "E0201",
			"top-level bindings are constants: use `let`, not `var`");
	it = tlw0_item_new(p->arena, TLW0_I_CONST, &t->loc);
	it->loc = tok(p)->loc;
	it->name = expect_ident(p, "a constant name");
	if (accept(p, TLW0_TOK_COLON))
		it->const_type = parse_type(p);
	expect(p, TLW0_TOK_ASSIGN, "after the constant name");
	it->const_value = parse_expr(p);
	expect(p, TLW0_TOK_SEMI, "after the constant");
	return it;
}

Tlw0Module *
tlw0_parse_module(
	Tlw0Arena      *arena,
	Tlw0Source     *src,
	Tlw0Diag       *diag
){
	Parser p;
	Tlw0Module *m;
	GHashTableIter hit;
	gpointer v;

	memset(&p, 0, sizeof(p));
	p.arena = arena;
	p.src = src;
	p.diag = diag;
	p.toks = tlw0_lex(arena, src, NULL, 0, src->len, diag);
	p.sigs = g_hash_table_new(g_str_hash, g_str_equal);

	m = TLW0_NEW(arena, Tlw0Module);
	m->src = src;
	m->imports = tlw0_arena_ptr_array(arena);
	m->items = tlw0_arena_ptr_array(arena);
	m->loc = tok(&p)->loc;

	if (at(&p, TLW0_TOK_KW_MODULE)) {
		advance(&p);
		m->loc = tok(&p)->loc;
		m->name = parse_path(&p);
		if (at_ident(&p, "prefix")) {
			Tlw0Token *s;

			advance(&p);
			s = expect(&p, TLW0_TOK_STRING, "naming the C prefix");
			if (s != NULL)
				m->c_prefix = s->text;
		}
		expect(&p, TLW0_TOK_SEMI, "after the module declaration");
	}

	while (!at(&p, TLW0_TOK_EOF)) {
		Tlw0Token *t;
		Tlw0Item *it;
		guint before;

		before = p.pos;
		t = tok(&p);
		it = NULL;
		switch (t->kind) {
		case TLW0_TOK_KW_IMPORT: {
			Tlw0Import *imp;

			advance(&p);
			imp = TLW0_NEW(arena, Tlw0Import);
			imp->loc = tok(&p)->loc;
			imp->path = parse_path(&p);
			if (at(&p, TLW0_TOK_COMMA) || at_ident(&p, "from")) {
				subset_error(&p, &imp->loc, "GIR imports (`import X from gir`)", "0.3.0");
				while (!at(&p, TLW0_TOK_SEMI) && !at(&p, TLW0_TOK_EOF))
					advance(&p);
				accept(&p, TLW0_TOK_SEMI);
				break;
			}
			if (accept(&p, TLW0_TOK_KW_AS))
				imp->alias = expect_ident(&p, "an import alias");
			expect(&p, TLW0_TOK_SEMI, "after the import");
			/* a malformed path was already reported; do not try to load it */
			if (imp->path != NULL)
				g_ptr_array_add(m->imports, imp);
			break;
		}
		case TLW0_TOK_KW_FN:
			it = parse_fn(&p);
			break;
		case TLW0_TOK_KW_PURE:
			/* `pure extern fn` (the prelude marks its pure functions): purity
			 * is checked by tallow only, so stage 0 reads the extern */
			if (tok_at(&p, 1)->kind == TLW0_TOK_KW_EXTERN) {
				advance(&p);
				continue;
			}
			subset_error(&p, &t->loc, "`pure fn`", "0.5.0");
			advance(&p);
			break;
		case TLW0_TOK_KW_ASYNC:
			subset_error(&p, &t->loc, "`async fn`", "0.7.0");
			advance(&p);
			break;
		case TLW0_TOK_KW_TYPE:
			it = parse_sum(&p);
			break;
		case TLW0_TOK_KW_STRUCT:
			advance(&p);
			it = tlw0_item_new(arena, TLW0_I_STRUCT, &t->loc);
			it->loc = tok(&p)->loc;
			it->name = expect_ident(&p, "a struct name");
			it->fields = parse_fields(&p);
			accept(&p, TLW0_TOK_SEMI);
			break;
		case TLW0_TOK_KW_EXTERN:
			it = parse_extern(&p);
			break;
		case TLW0_TOK_KW_LET:
		case TLW0_TOK_KW_VAR:
			it = parse_const(&p);
			break;
		case TLW0_TOK_KW_IFACE:
		case TLW0_TOK_KW_IMPL:
			subset_error(&p, &t->loc, "interfaces (`iface` / `impl`)", "0.6.0");
			advance(&p);
			/* skip the whole `{ ... }` body so its methods cause no cascade */
			while (!at(&p, TLW0_TOK_LBRACE) && !at(&p, TLW0_TOK_EOF))
				advance(&p);
			{
				gint depth;

				depth = 0;
				while (!at(&p, TLW0_TOK_EOF)) {
					if (at(&p, TLW0_TOK_LBRACE))
						depth++;
					else if (at(&p, TLW0_TOK_RBRACE))
						depth--;
					advance(&p);
					if (depth == 0)
						break;
				}
			}
			break;
		case TLW0_TOK_AT:
			subset_error(&p, &t->loc, "attributes (`@gtype`, `@specialize`)", "0.6.0");
			advance(&p);
			break;
		case TLW0_TOK_IDENT:
			if (strcmp(t->text, "test") == 0 && tok_at(&p, 1)->kind == TLW0_TOK_STRING) {
				subset_error(&p, &t->loc, "`test` blocks", "0.8.0");
				advance(&p);
				advance(&p);
				if (at(&p, TLW0_TOK_LBRACE))
					parse_block(&p, FALSE, NULL);
				break;
			}
			if (tok_at(&p, 1)->kind == TLW0_TOK_COLONCOLON) {
				parse_signature(&p);
				break;
			}
			if (tok_at(&p, 1)->kind == TLW0_TOK_LPAREN) {
				it = parse_definition(&p);
				break;
			}
			/* fall through */
		default:
			tlw0_diag_error(diag, &t->loc, "E0201",
				"expected an item (fn, type, struct, extern, let, import), found %s",
				describe(t));
			advance(&p);
			sync_item(&p);
			break;
		}
		if (it != NULL) {
			it->module = m;
			g_ptr_array_add(m->items, it);
		}
		if (p.pos == before)
			advance(&p);
	}

	/* every :: signature needs a definition */
	g_hash_table_iter_init(&hit, p.sigs);
	while (g_hash_table_iter_next(&hit, NULL, &v)) {
		SigInfo *sig;

		sig = v;
		if (!sig->used)
			tlw0_diag_error(diag, &sig->loc, "E0205",
				"signature `%s :: ...` has no definition", sig->name);
	}
	g_hash_table_unref(p.sigs);
	return m;
}
