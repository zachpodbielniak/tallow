/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw0-emit.c - render a checked program as gnu89 C.
 *
 * Lowering model (docs/reference/lowering.org is the contract):
 *
 *  - Every Tallow block is a C block; `let` declarations are hoisted to
 *    the top of their block (gnu89) and assigned in place.
 *  - Owning locals are declared with g_autofree / g_autoptr so scope exit
 *    frees them; moves are g_steal_pointer().
 *  - An expression may need statements before it (a match used as a
 *    value, `?`, array literals). Those go into the current statement's
 *    "pre" buffer, and temporaries it needs are declared in a block that
 *    wraps just that statement, so owned temporaries are freed when the
 *    statement ends.
 *  - match lowers to an if/else-if chain (bindings assigned at the top of
 *    each arm), so `break`/`continue` inside arms keep their loop meaning.
 *
 * The emitter writes unindented lines; a final pass re-indents the file
 * with tabs from brace depth.
 */

#include "tlw0-emit.h"
#include "tallow-rt.h"

#include <string.h>

typedef enum
{
	WANT_BORROW,
	WANT_OWN,
	WANT_ANY
} Want;

typedef struct
{
	const gchar *code;
	gboolean    owner_temp;  /* code names an owning temporary */
} CVal;

typedef struct
{
	Tlw0Program            *prog;
	const Tlw0EmitOptions  *opts;
	Tlw0Arena              *arena;
	Tlw0Item               *fn;
	gint                    tmp;
	GString                *pre;         /* current statement's prelude */
	GString                *decls;       /* current statement's temporaries */
	GString                *block_decls; /* current C block's hoisted lets */
	gboolean                uses_err;
	GString                *inline_fns;
	gint                    inline_count;
} Em;

static CVal emit_raw(Em *em, Tlw0Expr *e);
static const gchar *emit_val(Em *em, Tlw0Expr *e, Want want);
static const gchar *emit_block(Em *em, Tlw0Block *b, const gchar *prologue, Tlw0Expr *value,
                         const gchar *value_target, Want value_want);
static void emit_stmt(Em *em, Tlw0Stmt *s, GString *out);

/* ---------------------------------------------------------------------------
 * Small helpers
 * ------------------------------------------------------------------------- */

static gchar *
A(
	Em     *em,
	gchar  *s
){
	return tlw0_arena_take(em->arena, s);
}

static gchar *
fmt(
	Em             *em,
	const gchar    *f,
	...
) G_GNUC_PRINTF(2, 3);

static gchar *
fmt(
	Em             *em,
	const gchar    *f,
	...
){
	va_list ap;
	gchar *s;

	va_start(ap, f);
	s = g_strdup_vprintf(f, ap);
	va_end(ap);
	return A(em, s);
}

static CVal
cv(
	const gchar *code,
	gboolean    owner
){
	CVal v;

	v.code = code;
	v.owner_temp = owner;
	return v;
}

static const gchar *
new_tmp(
	Em             *em,
	const gchar    *stem
){
	return fmt(em, "tlw_%s%d", stem, em->tmp++);
}

static const gchar *
upper(
	Em             *em,
	const gchar    *s
){
	return A(em, g_ascii_strup(s, -1));
}

static const gchar *
snake(
	Em             *em,
	const gchar    *s
){
	return A(em, tlw0_snake_case(s));
}

/* C member name: snake for variants, verbatim for fields, never a keyword */
static const gchar *
member(
	Em             *em,
	const gchar    *s
){
	if (tlw0_is_c_reserved(s))
		return fmt(em, "%s_", s);
	return (const gchar *)s;
}

/* ---------------------------------------------------------------------------
 * Types
 * ------------------------------------------------------------------------- */

static const gchar *
scalar_ctype(
	const Tlw0Type *t
){
	switch (t->kind) {
	case TLW0_T_BOOL: return "gboolean";
	case TLW0_T_I8: return "gint8";
	case TLW0_T_I16: return "gint16";
	case TLW0_T_I32: return "gint32";
	case TLW0_T_I64: return "gint64";
	case TLW0_T_U8: return "guint8";
	case TLW0_T_U16: return "guint16";
	case TLW0_T_U32: return "guint32";
	case TLW0_T_U64: return "guint64";
	case TLW0_T_INT: return "gint";
	case TLW0_T_F32: return "gfloat";
	case TLW0_T_F64: return "gdouble";
	default: return NULL;
	}
}

static const gchar *
opt_stem(
	const Tlw0Type *t
){
	switch (t->kind) {
	case TLW0_T_BOOL: return "Bool";
	case TLW0_T_I8: return "I8";
	case TLW0_T_I16: return "I16";
	case TLW0_T_I32: return "I32";
	case TLW0_T_I64: return "I64";
	case TLW0_T_U8: return "U8";
	case TLW0_T_U16: return "U16";
	case TLW0_T_U32: return "U32";
	case TLW0_T_U64: return "U64";
	case TLW0_T_INT: return "Int";
	case TLW0_T_F32: return "F32";
	case TLW0_T_F64: return "F64";
	default: return NULL;
	}
}

/* the C type of a value; @own matters for `str` (const gchar * vs const gchar *) */
static const gchar *
ctype(
	Em             *em,
	const Tlw0Type *t,
	gboolean        own
){
	if (t->nullable && !tlw0_type_is_pointer(t)) {
		if (t->kind == TLW0_T_ENUM)
			return fmt(em, "%sOpt", t->item->c_name);
		return fmt(em, "TlwOpt%s", opt_stem(t));
	}
	switch (t->kind) {
	case TLW0_T_UNIT:
	case TLW0_T_NEVER:
	case TLW0_T_ERROR:
		return "void";
	case TLW0_T_STR:
		return own ? "gchar *" : "const gchar *";
	case TLW0_T_ARRAY:
		return tlw0_type_is_pointer(t->elem) ? "GPtrArray *" : "GArray *";
	case TLW0_T_MAP:
		return "GHashTable *";
	case TLW0_T_STRUCT:
	case TLW0_T_SUM:
		return fmt(em, "%s *", t->item->c_name);
	case TLW0_T_ENUM:
		return t->item->c_name;
	case TLW0_T_EXTERN:
		return fmt(em, "%s *", t->item->c_name);
	case TLW0_T_GERROR:
		return "GError *";
	default:
		return (const gchar *)scalar_ctype(t);
	}
}

/* declaration of a variable `name` of type t (pointer star attached to the name) */
static const gchar *
cdecl_var(
	Em             *em,
	const Tlw0Type *t,
	gboolean        own,
	const gchar    *name
){
	const gchar *ct;
	gsize n;

	ct = ctype(em, t, own);
	n = strlen(ct);
	if (n > 0 && ct[n - 1] == '*')
		return fmt(em, "%s%s", ct, name);
	return fmt(em, "%s %s", ct, name);
}

/* function releasing an owned value of type t */
static const gchar *
free_fn(
	Em             *em,
	const Tlw0Type *t
){
	switch (t->kind) {
	case TLW0_T_STR: return "g_free";
	case TLW0_T_ARRAY: return tlw0_type_is_pointer(t->elem) ? "g_ptr_array_unref" : "g_array_unref";
	case TLW0_T_MAP: return "g_hash_table_unref";
	case TLW0_T_STRUCT:
	case TLW0_T_SUM: return fmt(em, "%s_free", t->item->c_snake);
	case TLW0_T_EXTERN: return t->item->free_fn != NULL ? t->item->free_fn : NULL;
	case TLW0_T_GERROR: return "g_error_free";
	default: return NULL;
	}
}

/* zero value for an uninitialised declaration */
static const gchar *
zero_of(
	Em             *em,
	const Tlw0Type *t
){
	if (tlw0_type_is_pointer(t))
		return "NULL";
	if (t->nullable) {
		if (t->kind == TLW0_T_ENUM)
			return fmt(em, "%s_opt_none()", t->item->c_snake);
		return fmt(em, "tlw_opt_%s_none()", A(em, g_ascii_strdown(opt_stem(t), -1)));
	}
	if (t->kind == TLW0_T_ENUM)
		return fmt(em, "(%s)0", t->item->c_name);
	if (tlw0_type_is_float(t))
		return "0.0";
	return "0";
}

/*
 * decl_line:
 * A full declaration. Owning pointers get automatic cleanup:
 * g_autofree for str, g_autoptr for GLib containers and generated types,
 * a generated cleanup attribute for extern types.
 */
static const gchar *
decl_line(
	Em             *em,
	const Tlw0Type *t,
	gboolean        own,
	const gchar    *name
){
	if (own && tlw0_type_is_pointer(t)) {
		switch (t->kind) {
		case TLW0_T_STR:
			return fmt(em, "g_autofree gchar *%s = NULL;", name);
		case TLW0_T_ARRAY:
			return fmt(em, "g_autoptr(%s) %s = NULL;",
				tlw0_type_is_pointer(t->elem) ? "GPtrArray" : "GArray", name);
		case TLW0_T_MAP:
			return fmt(em, "g_autoptr(GHashTable) %s = NULL;", name);
		case TLW0_T_STRUCT:
		case TLW0_T_SUM:
			return fmt(em, "g_autoptr(%s) %s = NULL;", t->item->c_name, name);
		case TLW0_T_GERROR:
			return fmt(em, "g_autoptr(GError) %s = NULL;", name);
		case TLW0_T_EXTERN:
			if (t->item->free_fn != NULL)
				return fmt(em, "%s *%s __attribute__((cleanup(tlw_cleanup_%s))) = NULL;",
					t->item->c_name, name, t->item->name);
			break;
		default:
			break;
		}
	}
	return fmt(em, "%s = %s;", cdecl_var(em, t, own, name), zero_of(em, t));
}

/* GDestroyNotify for owned elements of a container (NULL for borrowed) */
static const gchar *
elem_free(
	Em             *em,
	const Tlw0Type *elem,
	gboolean        own
){
	const gchar *f;

	if (!tlw0_type_is_pointer(elem))
		return "g_free";  /* boxed scalar map values */
	if (!own)
		return "NULL";
	f = free_fn(em, elem);
	if (f == NULL)
		return "NULL";
	if (strcmp(f, "g_free") == 0)
		return "g_free";
	return fmt(em, "(GDestroyNotify)%s", f);
}

static const gchar *
opt_some(
	Em             *em,
	const Tlw0Type *inner,
	const gchar    *v
){
	if (inner->kind == TLW0_T_ENUM)
		return fmt(em, "%s_opt_some(%s)", inner->item->c_snake, v);
	return fmt(em, "tlw_opt_%s_some(%s)", A(em, g_ascii_strdown(opt_stem(inner), -1)), v);
}

static const gchar *
opt_none(
	Em             *em,
	const Tlw0Type *inner
){
	if (inner->kind == TLW0_T_ENUM)
		return fmt(em, "%s_opt_none()", inner->item->c_snake);
	return fmt(em, "tlw_opt_%s_none()", A(em, g_ascii_strdown(opt_stem(inner), -1)));
}

/* declare a statement-scoped temporary and return its name */
static const gchar *
stmt_tmp(
	Em             *em,
	const Tlw0Type *t,
	gboolean        own,
	const gchar    *stem
){
	const gchar *n;

	n = new_tmp(em, stem);
	g_string_append_printf(em->decls, "%s\n", decl_line(em, t, own, n));
	return n;
}

static const gchar *
stmt_tmp_raw(
	Em             *em,
	const gchar    *ctype_s,
	const gchar    *init,
	const gchar    *stem
){
	const gchar *n;
	gsize len;

	n = new_tmp(em, stem);
	len = strlen(ctype_s);
	g_string_append_printf(em->decls, "%s%s%s = %s;\n", ctype_s,
		len > 0 && ctype_s[len - 1] == '*' ? "" : " ", n, init);
	return n;
}

/* side-effect free and cheap to repeat: names and field reads */
static gboolean
is_pure(
	Tlw0Expr   *e
){
	if (e->kind == TLW0_E_IDENT)
		return TRUE;
	if (e->kind == TLW0_E_FIELD && e->a != NULL && e->a->ty != NULL &&
	    e->a->ty->kind != TLW0_T_ERROR)
		return is_pure(e->a);
	return FALSE;
}

/* evaluate @e once into a borrowing temporary unless it is pure */
static const gchar *
emit_once(
	Em         *em,
	Tlw0Expr   *e
){
	const gchar *code;
	const gchar *t;

	code = emit_val(em, e, WANT_BORROW);
	if (is_pure(e))
		return code;
	t = stmt_tmp(em, e->ty, FALSE, "v");
	g_string_append_printf(em->pre, "%s = %s;\n", t, code);
	return t;
}

/* ---------------------------------------------------------------------------
 * Literals
 * ------------------------------------------------------------------------- */

static const gchar *
c_string(
	Em             *em,
	const gchar    *s
){
	return fmt(em, "\"%s\"", A(em, tlw_str_c_escape(s)));
}

static const gchar *
int_literal(
	Em         *em,
	Tlw0Expr   *e
){
	if (e->ty->kind == TLW0_T_U64 || e->is_unsigned_lit)
		return fmt(em, "G_GUINT64_CONSTANT(%" G_GUINT64_FORMAT ")", e->uval);
	if (e->ival == G_MININT64)
		return "G_MININT64";
	if (e->ival > G_MAXINT32 || e->ival < G_MININT32) {
		if (e->ival < 0)
			return fmt(em, "(-G_GINT64_CONSTANT(%" G_GINT64_FORMAT "))", -e->ival);
		return fmt(em, "G_GINT64_CONSTANT(%" G_GINT64_FORMAT ")", e->ival);
	}
	if (e->ival < 0)
		return fmt(em, "(%" G_GINT64_FORMAT ")", e->ival);
	return fmt(em, "%" G_GINT64_FORMAT, e->ival);
}

static const gchar *
float_literal(
	Em         *em,
	Tlw0Expr   *e
){
	gchar buf[G_ASCII_DTOSTR_BUF_SIZE];

	g_ascii_dtostr(buf, sizeof(buf), e->fval);
	if (strchr(buf, '.') == NULL && strchr(buf, 'e') == NULL && strchr(buf, 'n') == NULL &&
	    strchr(buf, 'i') == NULL)
		return fmt(em, "%s.0", buf);
	if (e->fval < 0)
		return fmt(em, "(%s)", buf);
	return fmt(em, "%s", buf);
}

static const gchar *
char_literal(
	Em         *em,
	gint64      v
){
	if (v >= 0x20 && v < 0x7f && v != '\'' && v != '\\')
		return fmt(em, "'%c'", (gchar)v);
	switch (v) {
	case '\n': return "'\\n'";
	case '\t': return "'\\t'";
	case '\r': return "'\\r'";
	case '\0': return "'\\0'";
	case '\'': return "'\\''";
	case '\\': return "'\\\\'";
	default: return fmt(em, "((guint8)%" G_GINT64_FORMAT ")", v);
	}
}

/*
 * format_piece:
 * printf conversion and argument for one interpolated value, honouring
 * a spec such as `>8`, `<10`, `08`, `.2f`, `x`.
 */
static void
format_piece(
	Em             *em,
	Tlw0StrPart    *part,
	GString        *fmt_s,
	GString        *args
){
	Tlw0Expr *e;
	const gchar *spec;
	GString *flags;
	gchar conv;
	const gchar *code;
	const Tlw0Type *t;

	e = part->expr;
	t = e->ty;
	spec = part->spec != NULL ? part->spec : "";
	flags = g_string_new("%");
	conv = 0;
	if (*spec == '<') {
		g_string_append_c(flags, '-');
		spec++;
	} else if (*spec == '>') {
		spec++;
	}
	while (g_ascii_isdigit(*spec) || *spec == '.')
		g_string_append_c(flags, *spec++);
	if (*spec != '\0')
		conv = *spec;
	code = emit_val(em, e, WANT_BORROW);
	if (t->kind == TLW0_T_STR) {
		g_string_append_printf(fmt_s, "%ss", flags->str);
		g_string_append_printf(args, ", %s", code);
	} else if (t->kind == TLW0_T_BOOL) {
		g_string_append_printf(fmt_s, "%ss", flags->str);
		g_string_append_printf(args, ", tlw_bool_str(%s)", code);
	} else if (tlw0_type_is_float(t)) {
		gchar c;

		c = (conv == 'e' || conv == 'f' || conv == 'g') ? conv : 'g';
		g_string_append_printf(fmt_s, "%s%c", flags->str, c);
		g_string_append_printf(args, ", (gdouble)(%s)", code);
	} else if (t->kind == TLW0_T_I64 || t->kind == TLW0_T_U64) {
		const gchar *macro;
		gboolean uns;

		uns = t->kind == TLW0_T_U64 || conv == 'x' || conv == 'X' || conv == 'o';
		if (conv == 'x' || conv == 'X' || conv == 'o')
			macro = A(em, g_strdup_printf("G_GINT64_MODIFIER \"%c", conv));
		else
			macro = uns ? "G_GUINT64_FORMAT \"" : "G_GINT64_FORMAT \"";
		g_string_append_printf(fmt_s, "%s\" %s", flags->str, macro);
		g_string_append_printf(args, ", (%s)(%s)", uns ? "guint64" : "gint64", code);
	} else {
		gboolean uns;
		gchar c;

		uns = t->kind == TLW0_T_U8 || t->kind == TLW0_T_U16 || t->kind == TLW0_T_U32;
		c = conv == 'x' || conv == 'X' || conv == 'o' ? conv : (uns ? 'u' : 'd');
		if (c == 'x' || c == 'X' || c == 'o')
			uns = TRUE;
		g_string_append_printf(fmt_s, "%s%c", flags->str, c);
		g_string_append_printf(args, ", (%s)(%s)", uns ? "guint" : "gint", code);
	}
	g_string_free(flags, TRUE);
}

static CVal
emit_string(
	Em         *em,
	Tlw0Expr   *e
){
	GString *f;
	GString *args;
	guint i;
	gboolean interp;

	interp = FALSE;
	for (i = 0; i < e->parts->len; i++)
		if (((Tlw0StrPart *)g_ptr_array_index(e->parts, i))->expr != NULL)
			interp = TRUE;
	if (!interp) {
		GString *all;

		all = g_string_new(NULL);
		for (i = 0; i < e->parts->len; i++)
			g_string_append(all, ((Tlw0StrPart *)g_ptr_array_index(e->parts, i))->text);
		{
			const gchar *lit;

			lit = c_string(em, all->str);
			g_string_free(all, TRUE);
			return cv(lit, FALSE);
		}
	}
	f = g_string_new("\"");
	args = g_string_new(NULL);
	for (i = 0; i < e->parts->len; i++) {
		Tlw0StrPart *part;

		part = g_ptr_array_index(e->parts, i);
		if (part->expr == NULL) {
			g_autofree gchar *esc = tlw_str_c_escape(part->text);
			g_autofree gchar *pct = tlw_str_replace(esc, "%", "%%");

			g_string_append(f, pct);
		} else {
			format_piece(em, part, f, args);
		}
	}
	g_string_append_c(f, '"');
	{
		const gchar *code;
		g_autofree gchar *cleaned = NULL;

		/* drop empty "" fragments left by macro splicing */
		cleaned = tlw_str_replace(f->str, " \"\"", "");
		code = fmt(em, "g_strdup_printf(%s%s)", cleaned, args->str);
		g_string_free(f, TRUE);
		g_string_free(args, TRUE);
		return cv(code, FALSE);
	}
}

/* ---------------------------------------------------------------------------
 * Calls
 * ------------------------------------------------------------------------- */

/* argument list for a call; receiver (method calls) first */
static GString *
call_args(
	Em         *em,
	Tlw0Expr   *e
){
	GString *s;
	Tlw0Item *fn;
	guint i;
	guint off;

	fn = e->callee_item;
	s = g_string_new(NULL);
	off = 0;
	if (e->is_method) {
		Tlw0Param *prm;

		prm = g_ptr_array_index(fn->params, 0);
		g_string_append(s, emit_val(em, e->a->a, prm->own ? WANT_OWN : WANT_BORROW));
		off = 1;
	}
	for (i = 0; i < e->args->len; i++) {
		Tlw0Param *prm;

		prm = g_ptr_array_index(fn->params, i + off);
		if (s->len > 0)
			g_string_append(s, ", ");
		g_string_append(s, emit_val(em, g_ptr_array_index(e->args, i), prm->own ? WANT_OWN : WANT_BORROW));
	}
	return s;
}

/* value returned on failure by the current (fallible) function */
static const gchar *
fail_value(
	Em *em
){
	if (em->fn == NULL)
		return "";
	if (tlw0_type_is_pointer(em->fn->ret_ty))
		return "NULL";
	return "FALSE";
}

/*
 * emit_fallible_call:
 * Call a `! GError` function with &tlw_err. The result (if any) is held
 * in a temporary, owning when the function returns `own`.
 */
static CVal
emit_fallible_call(
	Em         *em,
	Tlw0Expr   *call
){
	Tlw0Item *fn;
	GString *args;
	CVal r;

	fn = call->callee_item;
	em->uses_err = TRUE;
	args = call_args(em, call);
	if (fn->ret_ty->kind == TLW0_T_UNIT) {
		g_string_append_printf(em->pre, "%s(%s%s&tlw_err);\n", fn->c_name, args->str,
			args->len > 0 ? ", " : "");
		r = cv("", FALSE);
	} else if (tlw0_type_is_pointer(fn->ret_ty)) {
		const gchar *t;

		t = stmt_tmp(em, fn->ret_ty, fn->ret_own, "r");
		g_string_append_printf(em->pre, "%s = %s(%s%s&tlw_err);\n", t, fn->c_name, args->str,
			args->len > 0 ? ", " : "");
		r = cv(t, fn->ret_own);
	} else {
		const gchar *t;

		t = stmt_tmp(em, fn->ret_ty, FALSE, "r");
		g_string_append_printf(em->pre, "%s(%s%s&%s, &tlw_err);\n", fn->c_name, args->str,
			args->len > 0 ? ", " : "", t);
		r = cv(t, FALSE);
	}
	g_string_free(args, TRUE);
	return r;
}

static CVal
emit_builtin(
	Em         *em,
	Tlw0Expr   *e
){
	Tlw0Expr *recv;
	Tlw0Type *rt;
	const gchar *a0;

	recv = e->is_method ? e->a->a : NULL;
	rt = recv != NULL ? recv->ty : NULL;
	switch ((Tlw0Builtin)e->builtin) {
	case TLW0_B_PANIC:
		g_string_append_printf(em->pre, "tlw_panic(%s);\n",
			emit_val(em, g_ptr_array_index(e->args, 0), WANT_BORROW));
		return cv("", FALSE);
	case TLW0_B_EXIT:
		g_string_append_printf(em->pre, "tlw_exit(%s);\n",
			emit_val(em, g_ptr_array_index(e->args, 0), WANT_BORROW));
		return cv("", FALSE);
	case TLW0_B_ASSERT: {
		Tlw0Expr *c;

		c = g_ptr_array_index(e->args, 0);
		g_string_append_printf(em->pre, "if (!(%s))\ntlw_panic(%s);\n", emit_val(em, c, WANT_BORROW),
			c_string(em, A(em, g_strdup_printf("assertion failed at %s:%d",
				c->loc.src != NULL ? c->loc.src->path : "?", c->loc.line))));
		return cv("", FALSE);
	}
	case TLW0_B_FAIL: {
		Tlw0Expr *a;

		a = g_ptr_array_index(e->args, 0);
		if (a->ty->kind == TLW0_T_GERROR) {
			g_string_append_printf(em->pre, "g_propagate_error(error, %s);\nreturn %s;\n",
				emit_val(em, a, WANT_OWN), fail_value(em));
		} else {
			g_string_append_printf(em->pre,
				"g_set_error_literal(error, TLW_ERROR, TLW_ERROR_FAILED, %s);\nreturn %s;\n",
				emit_val(em, a, WANT_BORROW), fail_value(em));
		}
		return cv("", FALSE);
	}
	case TLW0_B_DUP:
		return cv(fmt(em, "g_strdup(%s)", emit_val(em, recv, WANT_BORROW)), FALSE);
	case TLW0_B_OPT_UNWRAP:
		if (tlw0_type_is_pointer(rt)) {
			if (recv->mode == TLW0_MODE_OWNED)
				return cv(fmt(em, "((%s)tlw_unwrap(%s))", ctype(em, e->ty, TRUE),
					emit_val(em, recv, WANT_OWN)), FALSE);
			return cv(fmt(em, "((%s)tlw_unwrap(%s))", ctype(em, e->ty, FALSE),
				emit_val(em, recv, WANT_BORROW)), FALSE);
		}
		a0 = emit_once(em, recv);
		return cv(fmt(em, "(%s.has ? %s.val : (tlw_panic(\"unwrap of none\"), %s.val))", a0, a0, a0), FALSE);
	case TLW0_B_OPT_IS_SOME:
	case TLW0_B_OPT_IS_NONE: {
		gboolean some;

		some = e->builtin == TLW0_B_OPT_IS_SOME;
		a0 = emit_val(em, recv, WANT_BORROW);
		if (tlw0_type_is_pointer(rt))
			return cv(fmt(em, "(%s %s NULL)", a0, some ? "!=" : "=="), FALSE);
		return cv(fmt(em, "(%s(%s).has)", some ? "" : "!", a0), FALSE);
	}
	case TLW0_B_ARRAY_LEN:
		return cv(fmt(em, "((gint64)(%s)->len)", emit_val(em, recv, WANT_BORROW)), FALSE);
	case TLW0_B_ARRAY_IS_EMPTY:
		return cv(fmt(em, "((%s)->len == 0)", emit_val(em, recv, WANT_BORROW)), FALSE);
	case TLW0_B_ARRAY_PUSH: {
		Tlw0Expr *v;

		a0 = emit_once(em, recv);
		v = g_ptr_array_index(e->args, 0);
		if (tlw0_type_is_pointer(rt->elem))
			/* a borrowed `const gchar *` is stored as a plain gpointer */
			return cv(fmt(em, "g_ptr_array_add(%s, %s%s)", a0, rt->elem_own ? "" : "(gpointer)",
				emit_val(em, v, rt->elem_own ? WANT_OWN : WANT_BORROW)), FALSE);
		{
			const gchar *t;

			t = stmt_tmp(em, rt->elem, FALSE, "e");
			g_string_append_printf(em->pre, "%s = %s;\n", t, emit_val(em, v, WANT_BORROW));
			return cv(fmt(em, "g_array_append_vals(%s, &%s, 1)", a0, t), FALSE);
		}
	}
	case TLW0_B_ARRAY_POP:
		a0 = emit_once(em, recv);
		if (tlw0_type_is_pointer(rt->elem))
			return cv(fmt(em, "((%s)tlw_ptr_array_pop(%s))", ctype(em, rt->elem, rt->elem_own), a0), FALSE);
		{
			const gchar *t;

			t = stmt_tmp(em, rt->elem, FALSE, "e");
			g_string_append_printf(em->pre, "%s = g_array_index(%s, %s, tlw_array_pop_check(%s->len));\n"
				"g_array_set_size(%s, %s->len - 1);\n", t, a0, ctype(em, rt->elem, FALSE), a0, a0, a0);
			return cv(t, FALSE);
		}
	case TLW0_B_ARRAY_LAST:
		a0 = emit_once(em, recv);
		if (tlw0_type_is_pointer(rt->elem))
			return cv(fmt(em, "((%s)tlw_ptr_array_last(%s))", ctype(em, rt->elem, FALSE), a0), FALSE);
		return cv(fmt(em, "g_array_index(%s, %s, tlw_array_pop_check(%s->len))", a0,
			ctype(em, rt->elem, FALSE), a0), FALSE);
	case TLW0_B_ARRAY_INSERT:
		a0 = emit_once(em, recv);
		return cv(fmt(em, "tlw_ptr_array_insert(%s, %s, %s%s)", a0,
			emit_val(em, g_ptr_array_index(e->args, 0), WANT_BORROW), rt->elem_own ? "" : "(gpointer)",
			emit_val(em, g_ptr_array_index(e->args, 1), rt->elem_own ? WANT_OWN : WANT_BORROW)), FALSE);
	case TLW0_B_ARRAY_REMOVE:
		a0 = emit_once(em, recv);
		if (tlw0_type_is_pointer(rt->elem))
			return cv(fmt(em, "tlw_ptr_array_remove(%s, %s)", a0,
				emit_val(em, g_ptr_array_index(e->args, 0), WANT_BORROW)), FALSE);
		return cv(fmt(em, "g_array_remove_index(%s, tlw_index(%s, %s->len))", a0,
			emit_val(em, g_ptr_array_index(e->args, 0), WANT_BORROW), a0), FALSE);
	case TLW0_B_ARRAY_CLEAR:
		a0 = emit_val(em, recv, WANT_BORROW);
		if (tlw0_type_is_pointer(rt->elem))
			return cv(fmt(em, "g_ptr_array_set_size(%s, 0)", a0), FALSE);
		return cv(fmt(em, "g_array_set_size(%s, 0)", a0), FALSE);
	case TLW0_B_ARRAY_SORT:
		return cv(fmt(em, "tlw_str_array_sort(%s)", emit_val(em, recv, WANT_BORROW)), FALSE);
	case TLW0_B_ARRAY_JOIN:
		return cv(fmt(em, "tlw_str_join(%s, %s)", emit_val(em, recv, WANT_BORROW),
			emit_val(em, g_ptr_array_index(e->args, 0), WANT_BORROW)), FALSE);
	case TLW0_B_MAP_LEN:
		return cv(fmt(em, "((gint64)g_hash_table_size(%s))", emit_val(em, recv, WANT_BORROW)), FALSE);
	case TLW0_B_MAP_HAS:
	case TLW0_B_MAP_REMOVE: {
		const gchar *f;
		const gchar *k;

		f = e->builtin == TLW0_B_MAP_HAS ? "g_hash_table_contains" : "(void)g_hash_table_remove";
		a0 = emit_val(em, recv, WANT_BORROW);
		k = emit_val(em, g_ptr_array_index(e->args, 0), WANT_BORROW);
		if (rt->key->kind == TLW0_T_I64) {
			const gchar *t;

			t = stmt_tmp_raw(em, "gint64", "0", "k");
			g_string_append_printf(em->pre, "%s = %s;\n", t, k);
			return cv(fmt(em, "%s(%s, &%s)", f, a0, t), FALSE);
		}
		return cv(fmt(em, "%s(%s, %s)", f, a0, k), FALSE);
	}
	case TLW0_B_MAP_KEYS:
		if (rt->key->kind == TLW0_T_I64)
			return cv(fmt(em, "tlw_map_i64_keys_sorted(%s)", emit_val(em, recv, WANT_BORROW)), FALSE);
		return cv(fmt(em, "tlw_map_keys_sorted(%s)", emit_val(em, recv, WANT_BORROW)), FALSE);
	default:
		return cv("0", FALSE);
	}
}

/* ---------------------------------------------------------------------------
 * Match
 * ------------------------------------------------------------------------- */

/* condition testing @p against the C expression @acc of type @ty (NULL: always) */
static const gchar *
pat_cond(
	Em             *em,
	Tlw0Pattern    *p,
	const gchar    *acc,
	Tlw0Type       *ty
){
	switch (p->kind) {
	case TLW0_P_WILD:
	case TLW0_P_BIND:
		return NULL;
	case TLW0_P_INT:
		return fmt(em, "(%s == %" G_GINT64_FORMAT ")", acc, p->ival);
	case TLW0_P_CHAR:
		return fmt(em, "(%s == %s)", acc, char_literal(em, p->ival));
	case TLW0_P_STRING:
		return fmt(em, "tlw_str_eq(%s, %s)", acc, c_string(em, p->sval));
	case TLW0_P_BOOL:
		return p->bval ? fmt(em, "(%s)", acc) : fmt(em, "(!%s)", acc);
	case TLW0_P_NONE:
		if (tlw0_type_is_pointer(ty))
			return fmt(em, "(%s == NULL)", acc);
		return fmt(em, "(!(%s).has)", acc);
	case TLW0_P_SOME: {
		const gchar *inner;
		const gchar *sub;
		Tlw0Type *it;

		it = tlw0_type_strip_null(em->prog, ty);
		if (tlw0_type_is_pointer(ty)) {
			sub = pat_cond(em, p->sub, acc, it);
			inner = fmt(em, "(%s != NULL)", acc);
		} else {
			sub = pat_cond(em, p->sub, fmt(em, "(%s).val", acc), it);
			inner = fmt(em, "(%s).has", acc);
		}
		return sub != NULL ? fmt(em, "(%s && %s)", inner, sub) : inner;
	}
	case TLW0_P_VARIANT: {
		Tlw0Item *sum;
		Tlw0Variant *v;
		GString *c;
		guint i;
		const gchar *tag;

		sum = p->variant_of;
		v = g_ptr_array_index(sum->variants, (guint)p->variant_idx);
		tag = fmt(em, "%s_%s", sum->c_upper, upper(em, snake(em, v->name)));
		if (sum->is_enum)
			return fmt(em, "(%s == %s)", acc, tag);
		c = g_string_new(NULL);
		g_string_append_printf(c, "(%s)->tag == %s", acc, tag);
		for (i = 0; i < p->fields->len; i++) {
			Tlw0FieldPat *fp;
			const gchar *sub;
			guint j;
			Tlw0Type *fty;

			fp = g_ptr_array_index(p->fields, i);
			fty = NULL;
			for (j = 0; j < v->fields->len; j++)
				if (strcmp(((Tlw0Field *)g_ptr_array_index(v->fields, j))->name, fp->name) == 0)
					fty = ((Tlw0Field *)g_ptr_array_index(v->fields, j))->ty;
			if (fty == NULL || fp->pat == NULL)
				continue;
			sub = pat_cond(em, fp->pat, fmt(em, "(%s)->u.%s.%s", acc, member(em, snake(em, v->name)),
				member(em, fp->name)), fty);
			if (sub != NULL)
				g_string_append_printf(c, " && %s", sub);
		}
		return A(em, g_strdup_printf("(%s)", A(em, g_string_free_and_steal(c))));
	}
	default:
		return NULL;
	}
}

/* binding assignments ("x = acc") of @p; declarations go to em->decls */
static void
pat_binds(
	Em             *em,
	Tlw0Pattern    *p,
	const gchar    *acc,
	Tlw0Type       *ty,
	GPtrArray      *out
){
	switch (p->kind) {
	case TLW0_P_BIND:
		if (p->sym == NULL || !p->sym->used)
			return;
		g_string_append_printf(em->decls, "%s\n", decl_line(em, p->sym->ty, FALSE, p->sym->c_name));
		g_ptr_array_add(out, fmt(em, "%s = %s", p->sym->c_name, acc));
		return;
	case TLW0_P_SOME:
		if (tlw0_type_is_pointer(ty))
			pat_binds(em, p->sub, acc, tlw0_type_strip_null(em->prog, ty), out);
		else
			pat_binds(em, p->sub, fmt(em, "(%s).val", acc), tlw0_type_strip_null(em->prog, ty), out);
		return;
	case TLW0_P_VARIANT: {
		Tlw0Item *sum;
		Tlw0Variant *v;
		guint i;

		sum = p->variant_of;
		if (sum == NULL || sum->is_enum)
			return;
		v = g_ptr_array_index(sum->variants, (guint)p->variant_idx);
		for (i = 0; i < p->fields->len; i++) {
			Tlw0FieldPat *fp;
			guint j;
			Tlw0Type *fty;

			fp = g_ptr_array_index(p->fields, i);
			fty = NULL;
			for (j = 0; j < v->fields->len; j++)
				if (strcmp(((Tlw0Field *)g_ptr_array_index(v->fields, j))->name, fp->name) == 0)
					fty = ((Tlw0Field *)g_ptr_array_index(v->fields, j))->ty;
			if (fty == NULL || fp->pat == NULL)
				continue;
			pat_binds(em, fp->pat, fmt(em, "(%s)->u.%s.%s", acc, member(em, snake(em, v->name)),
				member(em, fp->name)), fty, out);
		}
		return;
	}
	default:
		return;
	}
}

static gboolean
pat_total(
	Tlw0Pattern    *p
){
	guint i;

	switch (p->kind) {
	case TLW0_P_WILD:
	case TLW0_P_BIND:
	case TLW0_P_NONE:
	case TLW0_P_BOOL:
		return TRUE;
	case TLW0_P_SOME:
	case TLW0_P_OK:
	case TLW0_P_ERR:
		return p->sub == NULL || p->sub->kind == TLW0_P_WILD || p->sub->kind == TLW0_P_BIND;
	case TLW0_P_VARIANT:
		for (i = 0; i < p->fields->len; i++) {
			Tlw0FieldPat *fp;

			fp = g_ptr_array_index(p->fields, i);
			if (fp->pat != NULL && fp->pat->kind != TLW0_P_WILD && fp->pat->kind != TLW0_P_BIND)
				return FALSE;
		}
		return TRUE;
	default:
		return FALSE;
	}
}

/*
 * emit_arm_body:
 * The body of one arm as C statements (inside the arm's braces). With a
 * @target the arm's value is stored there.
 */
static const gchar *
emit_arm_body(
	Em             *em,
	Tlw0Expr       *body,
	const gchar    *target,
	Want            want,
	const gchar    *pdecls,
	const gchar    *pstmts
){
	GString *out;
	GString *saved_pre;
	GString *saved_decls;
	GString *core;

	if (body->kind == TLW0_E_BLOCK) {
		const gchar *blk;

		blk = emit_block(em, body->block, fmt(em, "%s%s", pdecls, pstmts), body->value,
			(body->ty != NULL && body->ty->kind == TLW0_T_NEVER) ? NULL : target, want);
		return blk;
	}
	/* expression arm: its own statement context */
	saved_pre = em->pre;
	saved_decls = em->decls;
	em->pre = g_string_new(NULL);
	em->decls = g_string_new(NULL);
	core = g_string_new(NULL);
	if (target != NULL && body->ty->kind != TLW0_T_NEVER && body->ty->kind != TLW0_T_UNIT) {
		g_string_append_printf(core, "%s = %s;\n", target, emit_val(em, body, want));
	} else {
		CVal v;

		v = emit_raw(em, body);
		if (v.code[0] != '\0' && !v.owner_temp) {
			if (body->mode == TLW0_MODE_OWNED && tlw0_type_is_pointer(body->ty) && free_fn(em, body->ty) != NULL)
				g_string_append_printf(core, "%s(%s);\n", free_fn(em, body->ty), v.code);
			else if (body->ty->kind == TLW0_T_UNIT || body->kind == TLW0_E_CALL)
				g_string_append_printf(core, "%s;\n", v.code);
			else
				g_string_append_printf(core, "(void)(%s);\n", v.code);
		}
	}
	out = g_string_new("{\n");
	g_string_append(out, pdecls);
	g_string_append(out, em->decls->str);
	g_string_append(out, pstmts);
	g_string_append(out, em->pre->str);
	g_string_append(out, core->str);
	g_string_append(out, "}\n");
	g_string_free(core, TRUE);
	g_string_free(em->pre, TRUE);
	g_string_free(em->decls, TRUE);
	em->pre = saved_pre;
	em->decls = saved_decls;
	return A(em, g_string_free_and_steal(out));
}

/*
 * emit_match:
 * Lower a match to an if/else-if chain appended to em->pre. With a
 * @target each arm stores its value there.
 */
static void
emit_match(
	Em             *em,
	Tlw0Expr       *e,
	const gchar    *target,
	Want            want
){
	const gchar *scrut;
	Tlw0Type *sty;
	guint i;
	gboolean result;
	gboolean first;
	gboolean closed;
	CVal call;

	sty = e->a->ty;
	result = FALSE;
	for (i = 0; i < e->arms->len; i++) {
		Tlw0PatKind k;

		k = ((Tlw0MatchArm *)g_ptr_array_index(e->arms, i))->pat->kind;
		if (k == TLW0_P_OK || k == TLW0_P_ERR)
			result = TRUE;
	}
	if (result) {
		call = emit_fallible_call(em, e->a);
		scrut = call.code;
	} else {
		scrut = emit_once(em, e->a);
		call = cv(NULL, FALSE);
	}
	first = TRUE;
	closed = FALSE;
	for (i = 0; i < e->arms->len; i++) {
		Tlw0MatchArm *arm;
		const gchar *cond;
		GPtrArray *binds;
		gboolean last;
		const gchar *body;
		GString *prologue;
		GString *pdecl;

		arm = g_ptr_array_index(e->arms, i);
		last = i + 1 == e->arms->len;
		binds = g_ptr_array_new();
		prologue = g_string_new(NULL);
		pdecl = g_string_new(NULL);
		if (result) {
			Tlw0Pattern *p;

			p = arm->pat;
			cond = NULL;
			if (p->kind == TLW0_P_OK) {
				cond = "(tlw_err == NULL)";
				if (p->sub->kind == TLW0_P_BIND && p->sub->sym != NULL && p->sub->sym->used &&
				    e->a->ty->kind != TLW0_T_UNIT) {
					Tlw0Symbol *sym;

					sym = p->sub->sym;
					g_string_append_printf(pdecl, "%s\n", decl_line(em, sym->ty, sym->own, sym->c_name));
					if (sym->own)
						g_string_append_printf(prologue, "%s = g_steal_pointer(&%s);\n", sym->c_name, scrut);
					else
						g_string_append_printf(prologue, "%s = %s;\n", sym->c_name, scrut);
				}
			} else if (p->kind == TLW0_P_ERR) {
				cond = "(tlw_err != NULL)";
				if (p->sub->kind == TLW0_P_BIND && p->sub->sym != NULL && p->sub->sym->used)
					g_string_append_printf(pdecl, "g_autoptr(GError) %s = g_steal_pointer(&tlw_err);\n",
						p->sub->sym->c_name);
				else
					g_string_append(prologue, "g_clear_error(&tlw_err);\n");
			} else {
				g_string_append(prologue, "g_clear_error(&tlw_err);\n");
			}
		} else {
			cond = pat_cond(em, arm->pat, scrut, sty);
			pat_binds(em, arm->pat, scrut, sty, binds);
			if (arm->guard != NULL) {
				GString *c;
				guint k;

				c = g_string_new(NULL);
				if (cond != NULL)
					g_string_append(c, cond);
				for (k = 0; k < binds->len; k++)
					g_string_append_printf(c, "%s((void)(%s), TRUE)", c->len > 0 ? " && " : "",
						(const gchar *)g_ptr_array_index(binds, k));
				g_string_append_printf(c, "%s(%s)", c->len > 0 ? " && " : "",
					emit_val(em, arm->guard, WANT_BORROW));
				cond = A(em, g_string_free_and_steal(c));
				g_ptr_array_set_size(binds, 0);
			} else {
				guint k;

				for (k = 0; k < binds->len; k++)
					g_string_append_printf(prologue, "%s;\n", (const gchar *)g_ptr_array_index(binds, k));
			}
		}
		/* the last total arm becomes a plain `else` */
		if (last && arm->guard == NULL && pat_total(arm->pat) && !first)
			cond = NULL;
		body = emit_arm_body(em, arm->body, target, want, pdecl->str, prologue->str);
		g_string_free(pdecl, TRUE);
		if (cond == NULL) {
			if (first)
				g_string_append(em->pre, body);
			else
				g_string_append_printf(em->pre, "else %s", body);
			closed = TRUE;
			g_ptr_array_unref(binds);
			g_string_free(prologue, TRUE);
			break;
		}
		g_string_append_printf(em->pre, "%sif (%s) %s", first ? "" : "else ", cond, body);
		first = FALSE;
		g_ptr_array_unref(binds);
		g_string_free(prologue, TRUE);
	}
	if (!closed && !first)
		g_string_append(em->pre, "else {\ntlw_unreachable();\n}\n");
}

/* ---------------------------------------------------------------------------
 * Expressions
 * ------------------------------------------------------------------------- */

static const gchar *
emit_inline(
	Em         *em,
	Tlw0Expr   *e
){
	GString *fn;
	GString *call;
	const gchar *name;
	guint i;
	const gchar *rt;

	name = fmt(em, "tlw_inline_c%d", em->inline_count++);
	rt = ctype(em, e->ty, e->mode == TLW0_MODE_OWNED);
	fn = g_string_new(NULL);
	g_string_append_printf(fn, "/* inline c block from %s:%d */\nstatic inline %s\n%s(\n",
		e->loc.src != NULL ? e->loc.src->path : "?", e->loc.line, rt, name);
	call = g_string_new(NULL);
	if (e->args->len == 0)
		g_string_append(fn, "void\n");
	for (i = 0; i < e->args->len; i++) {
		Tlw0Expr *a;

		a = g_ptr_array_index(e->args, i);
		g_string_append_printf(fn, "%s%s\n", cdecl_var(em, a->ty, FALSE,
			(const gchar *)g_ptr_array_index(e->bind_names, i)), i + 1 < e->args->len ? "," : "");
		if (i > 0)
			g_string_append(call, ", ");
		g_string_append(call, emit_val(em, a, WANT_BORROW));
	}
	g_string_append(fn, "){\n");
	for (i = 0; i < e->args->len; i++)
		g_string_append_printf(fn, "(void)%s;\n", (const gchar *)g_ptr_array_index(e->bind_names, i));
	g_string_append(fn, "{\n");
	if (em->opts->line_directives && e->raw_loc.src != NULL)
		g_string_append_printf(fn, "#line %d \"%s\"\n", e->raw_loc.line, e->raw_loc.src->path);
	g_string_append(fn, e->raw);
	if (e->raw[0] != '\0' && e->raw[strlen(e->raw) - 1] != '\n')
		g_string_append_c(fn, '\n');
	if (em->opts->line_directives)
		g_string_append(fn, "/*TLW_LINE_RESTORE*/\n");
	g_string_append(fn, "}\n}\n\n");
	g_string_append(em->inline_fns, fn->str);
	g_string_free(fn, TRUE);
	{
		const gchar *c;

		c = fmt(em, "%s(%s)", name, call->str);
		g_string_free(call, TRUE);
		return c;
	}
}

static CVal
emit_index(
	Em         *em,
	Tlw0Expr   *e
){
	Tlw0Type *t;
	const gchar *a;
	const gchar *i;

	t = e->a->ty;
	if (t->kind == TLW0_T_STR)
		return cv(fmt(em, "tlw_str_at(%s, %s)", emit_val(em, e->a, WANT_BORROW),
			emit_val(em, e->b, WANT_BORROW)), FALSE);
	if (t->kind == TLW0_T_ARRAY) {
		a = emit_once(em, e->a);
		i = emit_val(em, e->b, WANT_BORROW);
		if (tlw0_type_is_pointer(t->elem))
			return cv(fmt(em, "((%s)g_ptr_array_index(%s, tlw_index(%s, %s->len)))",
				ctype(em, t->elem, t->elem_own), a, i, a), FALSE);
		return cv(fmt(em, "g_array_index(%s, %s, tlw_index(%s, %s->len))", a,
			ctype(em, t->elem, FALSE), i, a), FALSE);
	}
	/* map lookup */
	a = emit_val(em, e->a, WANT_BORROW);
	i = emit_val(em, e->b, WANT_BORROW);
	if (t->key->kind == TLW0_T_I64) {
		const gchar *k;

		k = stmt_tmp_raw(em, "gint64", "0", "k");
		g_string_append_printf(em->pre, "%s = %s;\n", k, i);
		i = fmt(em, "&%s", k);
	}
	if (tlw0_type_is_pointer(t->elem))
		return cv(fmt(em, "((%s)g_hash_table_lookup(%s, %s))", ctype(em, t->elem, FALSE), a, i), FALSE);
	{
		const gchar *p;

		p = stmt_tmp_raw(em, "gpointer", "NULL", "p");
		return cv(fmt(em, "((%s = g_hash_table_lookup(%s, %s)) != NULL ? %s : %s)", p, a, i,
			opt_some(em, t->elem, fmt(em, "*(%s *)%s", ctype(em, t->elem, FALSE), p)),
			opt_none(em, t->elem)), FALSE);
	}
}

/* binary operators; && and || with statement-needing operands short-circuit by hand */
static CVal
emit_binary(
	Em         *em,
	Tlw0Expr   *e
){
	static const gchar *ops[] = { "+", "-", "*", "/", "%", "==", "!=", "<", "<=", ">", ">=",
	                              "&&", "||", "&", "|", "^", "<<", ">>" };
	Tlw0Type *lt;
	const gchar *l;
	const gchar *r;

	lt = e->a->ty;
	if (e->op == TLW0_OP_AND || e->op == TLW0_OP_OR) {
		GString *saved_pre;
		GString *rpre;

		l = emit_val(em, e->a, WANT_BORROW);
		saved_pre = em->pre;
		rpre = g_string_new(NULL);
		em->pre = rpre;
		r = emit_val(em, e->b, WANT_BORROW);
		em->pre = saved_pre;
		if (rpre->len == 0) {
			g_string_free(rpre, TRUE);
			return cv(fmt(em, "(%s %s %s)", l, ops[e->op], r), FALSE);
		}
		{
			const gchar *t;

			t = stmt_tmp_raw(em, "gboolean", "FALSE", "b");
			g_string_append_printf(em->pre, "%s = %s;\nif (%s%s) {\n%s%s = %s;\n}\n", t, l,
				e->op == TLW0_OP_AND ? "" : "!", t, rpre->str, t, r);
			g_string_free(rpre, TRUE);
			return cv(t, FALSE);
		}
	}
	if ((e->op == TLW0_OP_EQ || e->op == TLW0_OP_NE) &&
	    (e->a->kind == TLW0_E_NONE || e->b->kind == TLW0_E_NONE)) {
		Tlw0Expr *x;

		x = e->a->kind == TLW0_E_NONE ? e->b : e->a;
		l = emit_val(em, x, WANT_BORROW);
		if (tlw0_type_is_pointer(x->ty))
			return cv(fmt(em, "(%s %s NULL)", l, e->op == TLW0_OP_EQ ? "==" : "!="), FALSE);
		return cv(fmt(em, "(%s(%s).has)", e->op == TLW0_OP_EQ ? "!" : "", l), FALSE);
	}
	l = emit_val(em, e->a, WANT_BORROW);
	r = emit_val(em, e->b, WANT_BORROW);
	if (lt->kind == TLW0_T_STR) {
		if (e->op == TLW0_OP_EQ)
			return cv(fmt(em, "tlw_str_eq(%s, %s)", l, r), FALSE);
		if (e->op == TLW0_OP_NE)
			return cv(fmt(em, "(!tlw_str_eq(%s, %s))", l, r), FALSE);
		return cv(fmt(em, "(tlw_str_cmp(%s, %s) %s 0)", l, r, ops[e->op]), FALSE);
	}
	/* narrow integer arithmetic is truncated back to its type */
	if (e->op <= TLW0_OP_MOD || (e->op >= TLW0_OP_BITAND && e->op <= TLW0_OP_SHR)) {
		if (lt->kind == TLW0_T_I8 || lt->kind == TLW0_T_I16 || lt->kind == TLW0_T_U8 || lt->kind == TLW0_T_U16)
			return cv(fmt(em, "((%s)(%s %s %s))", ctype(em, lt, FALSE), l, ops[e->op], r), FALSE);
	}
	return cv(fmt(em, "(%s %s %s)", l, ops[e->op], r), FALSE);
}

static CVal
emit_coalesce(
	Em         *em,
	Tlw0Expr   *e
){
	Tlw0Type *at;
	Want w;
	const gchar *t;
	const gchar *a;
	GString *saved_pre;
	GString *bpre;
	const gchar *b;

	at = e->a->ty;
	w = e->mode == TLW0_MODE_OWNED ? WANT_OWN : WANT_BORROW;
	if (tlw0_type_is_pointer(at)) {
		if (e->a->mode == TLW0_MODE_OWNED) {
			t = stmt_tmp(em, at, TRUE, "c");
			g_string_append_printf(em->pre, "%s = %s;\n", t, emit_val(em, e->a, WANT_OWN));
			a = fmt(em, "g_steal_pointer(&%s)", t);
		} else {
			a = emit_val(em, e->a, w);
			if (!is_pure(e->a)) {
				/* evaluated once: the temporary is both the test and the value */
				t = stmt_tmp(em, at, FALSE, "c");
				g_string_append_printf(em->pre, "%s = %s;\n", t, a);
				a = t;
			} else {
				t = a;
			}
		}
	} else {
		t = stmt_tmp(em, at, FALSE, "c");
		g_string_append_printf(em->pre, "%s = %s;\n", t, emit_val(em, e->a, WANT_BORROW));
		a = NULL;
	}
	saved_pre = em->pre;
	bpre = g_string_new(NULL);
	em->pre = bpre;
	b = emit_val(em, e->b, w);
	em->pre = saved_pre;
	if (bpre->len > 0) {
		const gchar *r;

		r = stmt_tmp(em, e->ty, e->mode == TLW0_MODE_OWNED, "c");
		if (tlw0_type_is_pointer(at))
			g_string_append_printf(em->pre, "if (%s != NULL) {\n%s = %s;\n} else {\n%s%s = %s;\n}\n",
				t, r, a, bpre->str, r, b);
		else
			g_string_append_printf(em->pre, "if (%s.has) {\n%s = %s;\n} else {\n%s%s = %s;\n}\n",
				t, r, e->b->ty->nullable ? t : fmt(em, "%s.val", t), bpre->str, r, b);
		g_string_free(bpre, TRUE);
		return cv(r, e->mode == TLW0_MODE_OWNED);
	}
	g_string_free(bpre, TRUE);
	if (tlw0_type_is_pointer(at))
		return cv(fmt(em, "(%s != NULL ? %s : %s)", t, a, b), FALSE);
	return cv(fmt(em, "(%s.has ? %s : %s)", t, e->b->ty->nullable ? t : fmt(em, "%s.val", t), b), FALSE);
}

static CVal
emit_construct(
	Em         *em,
	Tlw0Expr   *e
){
	GPtrArray *fields;
	GString *args;
	guint i;
	const gchar *fn;

	if (e->variant_of != NULL) {
		Tlw0Variant *v;

		v = g_ptr_array_index(e->variant_of->variants, (guint)e->variant_idx);
		if (e->variant_of->is_enum)
			return cv(fmt(em, "%s_%s", e->variant_of->c_upper, upper(em, snake(em, v->name))), FALSE);
		fields = v->fields;
		fn = fmt(em, "%s_new_%s", e->variant_of->c_snake, snake(em, v->name));
	} else {
		fields = e->ty->item->fields;
		fn = fmt(em, "%s_new", e->ty->item->c_snake);
	}
	args = g_string_new(NULL);
	for (i = 0; i < fields->len; i++) {
		Tlw0Field *f;
		Tlw0FieldInit *given;
		guint k;

		f = g_ptr_array_index(fields, i);
		given = NULL;
		for (k = 0; k < e->fields->len; k++)
			if (strcmp(((Tlw0FieldInit *)g_ptr_array_index(e->fields, k))->name, f->name) == 0)
				given = g_ptr_array_index(e->fields, k);
		if (i > 0)
			g_string_append(args, ", ");
		if (given != NULL)
			g_string_append(args, emit_val(em, given->value, f->own ? WANT_OWN : WANT_BORROW));
		else
			g_string_append(args, zero_of(em, f->ty));
	}
	{
		const gchar *c;

		c = fmt(em, "%s(%s)", fn, args->str);
		g_string_free(args, TRUE);
		return cv(c, FALSE);
	}
}

static CVal
emit_raw(
	Em         *em,
	Tlw0Expr   *e
){
	switch (e->kind) {
	case TLW0_E_INT:
		return cv(int_literal(em, e), FALSE);
	case TLW0_E_FLOAT:
		return cv(float_literal(em, e), FALSE);
	case TLW0_E_CHAR:
		return cv(char_literal(em, e->ival), FALSE);
	case TLW0_E_BOOL:
		return cv(e->bval ? "TRUE" : "FALSE", FALSE);
	case TLW0_E_STRING:
		return emit_string(em, e);
	case TLW0_E_NONE:
		if (tlw0_type_is_pointer(e->ty))
			return cv("NULL", FALSE);
		return cv(opt_none(em, tlw0_type_strip_null(em->prog, e->ty)), FALSE);
	case TLW0_E_SOME:
		if (tlw0_type_is_pointer(e->ty))
			return emit_raw(em, e->a);
		return cv(opt_some(em, e->a->ty, emit_val(em, e->a, WANT_BORROW)), FALSE);
	case TLW0_E_IDENT:
		if (e->sym != NULL && e->sym->kind == TLW0_SYM_ITEM)
			return cv(e->sym->item->c_name, FALSE);
		return cv(e->sym != NULL ? e->sym->c_name : e->name, FALSE);
	case TLW0_E_FIELD:
		if (e->a->ty->kind == TLW0_T_GERROR) {
			if (strcmp(e->name, "code") == 0)
				return cv(fmt(em, "((gint64)(%s)->code)", emit_val(em, e->a, WANT_BORROW)), FALSE);
			return cv(fmt(em, "(%s)->message", emit_val(em, e->a, WANT_BORROW)), FALSE);
		}
		return cv(fmt(em, "(%s)->%s", emit_val(em, e->a, WANT_BORROW), member(em, e->name)), FALSE);
	case TLW0_E_CALL:
		if (e->builtin != TLW0_B_NONE)
			return emit_builtin(em, e);
		if (e->fallible_call)
			return emit_fallible_call(em, e);
		{
			GString *args;
			const gchar *c;

			args = call_args(em, e);
			c = fmt(em, "%s(%s)", e->callee_item->c_name, args->str);
			g_string_free(args, TRUE);
			return cv(c, FALSE);
		}
	case TLW0_E_INDEX:
		return emit_index(em, e);
	case TLW0_E_SLICE:
		if (e->c == NULL)
			return cv(fmt(em, "tlw_str_slice_from(%s, %s)", emit_val(em, e->a, WANT_BORROW),
				emit_val(em, e->b, WANT_BORROW)), FALSE);
		return cv(fmt(em, "tlw_str_slice(%s, %s, %s)", emit_val(em, e->a, WANT_BORROW),
			emit_val(em, e->b, WANT_BORROW), emit_val(em, e->c, WANT_BORROW)), FALSE);
	case TLW0_E_UNARY:
		return cv(fmt(em, "(%s%s)", e->op == TLW0_OP_NEG ? "-" : e->op == TLW0_OP_NOT ? "!" : "~",
			emit_val(em, e->a, WANT_BORROW)), FALSE);
	case TLW0_E_BINARY:
		return emit_binary(em, e);
	case TLW0_E_CAST:
		return cv(fmt(em, "((%s)(%s))", ctype(em, e->ty, FALSE), emit_val(em, e->a, WANT_BORROW)), FALSE);
	case TLW0_E_TRY: {
		CVal v;

		v = emit_fallible_call(em, e->a);
		g_string_append_printf(em->pre, "if (tlw_err != NULL) {\ng_propagate_error(error, tlw_err);\nreturn %s;\n}\n",
			fail_value(em));
		return v;
	}
	case TLW0_E_COALESCE:
		return emit_coalesce(em, e);
	case TLW0_E_CONSTRUCT:
		return emit_construct(em, e);
	case TLW0_E_ARRAY: {
		Tlw0Type *t;
		const gchar *create;
		const gchar *tmp;
		guint i;

		t = e->ty;
		if (tlw0_type_is_pointer(t->elem))
			create = fmt(em, "g_ptr_array_new_with_free_func(%s)", elem_free(em, t->elem, t->elem_own));
		else
			create = fmt(em, "g_array_new(FALSE, TRUE, sizeof(%s))", ctype(em, t->elem, FALSE));
		if (t->elem_own == FALSE && tlw0_type_is_pointer(t->elem))
			create = "g_ptr_array_new()";
		if (e->args->len == 0)
			return cv(create, FALSE);
		tmp = stmt_tmp(em, t, TRUE, "a");
		g_string_append_printf(em->pre, "%s = %s;\n", tmp, create);
		for (i = 0; i < e->args->len; i++) {
			Tlw0Expr *el;

			el = g_ptr_array_index(e->args, i);
			if (tlw0_type_is_pointer(t->elem)) {
				g_string_append_printf(em->pre, "g_ptr_array_add(%s, %s);\n", tmp,
					emit_val(em, el, t->elem_own ? WANT_OWN : WANT_BORROW));
			} else {
				const gchar *v;

				v = stmt_tmp(em, t->elem, FALSE, "e");
				g_string_append_printf(em->pre, "%s = %s;\ng_array_append_vals(%s, &%s, 1);\n", v,
					emit_val(em, el, WANT_BORROW), tmp, v);
			}
		}
		return cv(tmp, TRUE);
	}
	case TLW0_E_MAP: {
		Tlw0Type *t;
		const gchar *create;
		const gchar *tmp;
		guint i;

		t = e->ty;
		create = fmt(em, "%s(%s)", t->key->kind == TLW0_T_I64 ? "tlw_i64_map_new" : "tlw_str_map_new",
			elem_free(em, t->elem, t->elem_own));
		if (e->keys->len == 0)
			return cv(create, FALSE);
		tmp = stmt_tmp(em, t, TRUE, "m");
		g_string_append_printf(em->pre, "%s = %s;\n", tmp, create);
		for (i = 0; i < e->keys->len; i++) {
			Tlw0Expr *k;
			Tlw0Expr *v;
			const gchar *kc;
			const gchar *vc;

			k = g_ptr_array_index(e->keys, i);
			v = g_ptr_array_index(e->args, i);
			kc = t->key->kind == TLW0_T_I64 ? fmt(em, "tlw_box_i64(%s)", emit_val(em, k, WANT_BORROW))
			                                : fmt(em, "g_strdup(%s)", emit_val(em, k, WANT_BORROW));
			if (tlw0_type_is_pointer(t->elem)) {
				vc = emit_val(em, v, t->elem_own ? WANT_OWN : WANT_BORROW);
			} else {
				const gchar *bx;

				bx = stmt_tmp(em, t->elem, FALSE, "e");
				g_string_append_printf(em->pre, "%s = %s;\n", bx, emit_val(em, v, WANT_BORROW));
				vc = fmt(em, "g_memdup2(&%s, sizeof(%s))", bx, bx);
			}
			g_string_append_printf(em->pre, "g_hash_table_replace(%s, %s, %s);\n", tmp, kc, vc);
		}
		return cv(tmp, TRUE);
	}
	case TLW0_E_MATCH: {
		const gchar *t;
		gboolean own;

		if (e->ty->kind == TLW0_T_UNIT || e->ty->kind == TLW0_T_NEVER) {
			emit_match(em, e, NULL, WANT_ANY);
			return cv("", FALSE);
		}
		own = e->mode == TLW0_MODE_OWNED;
		t = stmt_tmp(em, e->ty, own, "m");
		emit_match(em, e, t, own ? WANT_OWN : WANT_BORROW);
		return cv(t, own);
	}
	case TLW0_E_IS: {
		Tlw0Variant *v;
		const gchar *tag;

		v = g_ptr_array_index(e->variant_of->variants, (guint)e->variant_idx);
		tag = fmt(em, "%s_%s", e->variant_of->c_upper, upper(em, snake(em, v->name)));
		if (e->variant_of->is_enum)
			return cv(fmt(em, "(%s == %s)", emit_val(em, e->a, WANT_BORROW), tag), FALSE);
		return cv(fmt(em, "((%s)->tag == %s)", emit_val(em, e->a, WANT_BORROW), tag), FALSE);
	}
	case TLW0_E_INLINE:
		return cv(emit_inline(em, e), FALSE);
	case TLW0_E_BLOCK: {
		const gchar *t;
		gboolean own;

		if (e->ty->kind == TLW0_T_UNIT || e->ty->kind == TLW0_T_NEVER) {
			g_string_append(em->pre, emit_block(em, e->block, NULL, e->value, NULL, WANT_ANY));
			return cv("", FALSE);
		}
		own = e->mode == TLW0_MODE_OWNED;
		t = stmt_tmp(em, e->ty, own, "k");
		g_string_append(em->pre, emit_block(em, e->block, NULL, e->value, t, own ? WANT_OWN : WANT_BORROW));
		return cv(t, own);
	}
	}
	return cv("0", FALSE);
}

/*
 * emit_val:
 * The C expression for @e as the consumer wants it: WANT_OWN moves or
 * copies into an owning slot, WANT_BORROW parks fresh owned values in a
 * statement temporary so they are freed when the statement ends.
 */
static const gchar *
emit_val(
	Em         *em,
	Tlw0Expr   *e,
	Want        want
){
	CVal v;

	v = emit_raw(em, e);
	if (e->ty == NULL || !tlw0_type_is_pointer(e->ty) || want == WANT_ANY)
		return v.code;
	if (want == WANT_OWN) {
		if (v.owner_temp)
			return fmt(em, "g_steal_pointer(&%s)", v.code);
		switch (e->mode) {
		case TLW0_MODE_LOCAL_OWN:
			return fmt(em, "g_steal_pointer(&%s)", v.code);
		case TLW0_MODE_LITERAL:
			return fmt(em, "g_strdup(%s)", v.code);
		default:
			return v.code;
		}
	}
	/* WANT_BORROW */
	if (e->mode == TLW0_MODE_OWNED && !v.owner_temp && strcmp(v.code, "NULL") != 0) {
		const gchar *t;

		t = stmt_tmp(em, e->ty, TRUE, "t");
		return fmt(em, "(%s = %s)", t, v.code);
	}
	return v.code;
}

/* ---------------------------------------------------------------------------
 * Statements
 * ------------------------------------------------------------------------- */

/* run @fn for one statement with its own temporaries and prelude */
typedef struct
{
	GString *pre;
	GString *decls;
} StmtSave;

static StmtSave
stmt_begin(
	Em *em
){
	StmtSave s;

	s.pre = em->pre;
	s.decls = em->decls;
	em->pre = g_string_new(NULL);
	em->decls = g_string_new(NULL);
	return s;
}

/* close a statement: wrap in a block when it declared temporaries */
static void
stmt_end(
	Em         *em,
	StmtSave    s,
	GString    *core,
	GString    *out
){
	if (em->decls->len > 0) {
		g_string_append(out, "{\n");
		g_string_append(out, em->decls->str);
		g_string_append(out, em->pre->str);
		g_string_append(out, core->str);
		g_string_append(out, "}\n");
	} else {
		g_string_append(out, em->pre->str);
		g_string_append(out, core->str);
	}
	g_string_free(em->pre, TRUE);
	g_string_free(em->decls, TRUE);
	em->pre = s.pre;
	em->decls = s.decls;
}

static void
emit_return_value(
	Em         *em,
	Tlw0Expr   *v,
	GString    *core
){
	Tlw0Item *fn;

	fn = em->fn;
	if (v == NULL || fn->ret_ty->kind == TLW0_T_UNIT) {
		if (v != NULL) {
			CVal x;

			x = emit_raw(em, v);
			if (x.code[0] != '\0')
				g_string_append_printf(core, "%s;\n", x.code);
		}
		g_string_append(core, fn->fallible ? "return TRUE;\n" : "return;\n");
		return;
	}
	if (v->ty->kind == TLW0_T_NEVER) {
		CVal x;

		x = emit_raw(em, v);
		if (x.code[0] != '\0')
			g_string_append_printf(core, "%s;\n", x.code);
		return;
	}
	if (fn->fallible && !tlw0_type_is_pointer(fn->ret_ty)) {
		g_string_append_printf(core, "*out_result = %s;\nreturn TRUE;\n", emit_val(em, v, WANT_BORROW));
		return;
	}
	g_string_append_printf(core, "return %s;\n", emit_val(em, v, fn->ret_own ? WANT_OWN : WANT_BORROW));
}

/* assignment to a name, field or index */
static void
emit_assign(
	Em         *em,
	Tlw0Stmt   *s,
	GString    *core
){
	Tlw0Expr *t;
	static const gchar *ops[] = { "+=", "-=", "*=", "/=", "%=" };

	t = s->expr2;
	if (s->compound) {
		const gchar *lhs;

		lhs = emit_val(em, t, WANT_BORROW);
		if (t->ty->kind == TLW0_T_I8 || t->ty->kind == TLW0_T_I16 || t->ty->kind == TLW0_T_U8 ||
		    t->ty->kind == TLW0_T_U16)
			g_string_append_printf(core, "%s = (%s)(%s %c %s);\n", lhs, ctype(em, t->ty, FALSE), lhs,
				ops[s->op][0], emit_val(em, s->expr, WANT_BORROW));
		else
			g_string_append_printf(core, "%s %s %s;\n", lhs, ops[s->op], emit_val(em, s->expr, WANT_BORROW));
		return;
	}
	if (t->kind == TLW0_E_IDENT) {
		Tlw0Symbol *sym;
		const gchar *v;

		sym = t->sym;
		if (sym != NULL && sym->own && tlw0_type_is_pointer(sym->ty)) {
			const gchar *tmp;

			v = emit_val(em, s->expr, WANT_OWN);
			tmp = stmt_tmp_raw(em, ctype(em, sym->ty, TRUE), "NULL", "n");
			g_string_append_printf(core, "%s = %s;\ng_clear_pointer(&%s, %s);\n%s = %s;\n", tmp, v,
				sym->c_name, free_fn(em, sym->ty), sym->c_name, tmp);
			return;
		}
		g_string_append_printf(core, "%s = %s;\n", sym != NULL ? sym->c_name : t->name,
			emit_val(em, s->expr, WANT_BORROW));
		return;
	}
	if (t->kind == TLW0_E_FIELD) {
		const gchar *obj;
		Tlw0Type *st;
		gboolean own;
		guint i;

		st = t->a->ty;
		own = FALSE;
		if (st->kind == TLW0_T_STRUCT)
			for (i = 0; i < st->item->fields->len; i++) {
				Tlw0Field *f;

				f = g_ptr_array_index(st->item->fields, i);
				if (strcmp(f->name, t->name) == 0)
					own = f->own;
			}
		obj = emit_once(em, t->a);
		if (own && tlw0_type_is_pointer(t->ty)) {
			const gchar *tmp;

			tmp = stmt_tmp_raw(em, ctype(em, t->ty, TRUE), "NULL", "n");
			g_string_append_printf(core, "%s = %s;\ng_clear_pointer(&(%s)->%s, %s);\n(%s)->%s = %s;\n", tmp,
				emit_val(em, s->expr, WANT_OWN), obj, member(em, t->name), free_fn(em, t->ty),
				obj, member(em, t->name), tmp);
			return;
		}
		g_string_append_printf(core, "(%s)->%s = %s;\n", obj, member(em, t->name),
			emit_val(em, s->expr, WANT_BORROW));
		return;
	}
	if (t->kind == TLW0_E_INDEX) {
		Tlw0Type *ct;
		const gchar *a;

		ct = t->a->ty;
		if (ct->kind == TLW0_T_ARRAY) {
			a = emit_once(em, t->a);
			if (tlw0_type_is_pointer(ct->elem))
				g_string_append_printf(core, "tlw_ptr_array_set(%s, %s, %s);\n", a,
					emit_val(em, t->b, WANT_BORROW),
					emit_val(em, s->expr, ct->elem_own ? WANT_OWN : WANT_BORROW));
			else
				g_string_append_printf(core, "g_array_index(%s, %s, tlw_index(%s, %s->len)) = %s;\n", a,
					ctype(em, ct->elem, FALSE), emit_val(em, t->b, WANT_BORROW), a,
					emit_val(em, s->expr, WANT_BORROW));
			return;
		}
		if (ct->kind == TLW0_T_MAP) {
			const gchar *k;
			const gchar *v;

			a = emit_val(em, t->a, WANT_BORROW);
			k = ct->key->kind == TLW0_T_I64 ? fmt(em, "tlw_box_i64(%s)", emit_val(em, t->b, WANT_BORROW))
			                                : fmt(em, "g_strdup(%s)", emit_val(em, t->b, WANT_BORROW));
			if (tlw0_type_is_pointer(ct->elem)) {
				v = emit_val(em, s->expr, ct->elem_own ? WANT_OWN : WANT_BORROW);
			} else {
				const gchar *bx;

				bx = stmt_tmp(em, ct->elem, FALSE, "e");
				g_string_append_printf(em->pre, "%s = %s;\n", bx, emit_val(em, s->expr, WANT_BORROW));
				v = fmt(em, "g_memdup2(&%s, sizeof(%s))", bx, bx);
			}
			g_string_append_printf(core, "g_hash_table_replace(%s, %s, %s);\n", a, k, v);
			return;
		}
	}
}

/* an expression used as a statement: drop (free) any owned result */
static void
emit_expr_stmt(
	Em         *em,
	Tlw0Expr   *e,
	GString    *core
){
	CVal v;

	if (e->kind == TLW0_E_MATCH) {
		emit_match(em, e, NULL, WANT_ANY);
		return;
	}
	v = emit_raw(em, e);
	if (v.code[0] == '\0' || v.owner_temp)
		return;
	if (e->ty != NULL && tlw0_type_is_pointer(e->ty) && e->mode == TLW0_MODE_OWNED &&
	    free_fn(em, e->ty) != NULL) {
		g_string_append_printf(core, "%s(%s);\n", free_fn(em, e->ty), v.code);
		return;
	}
	/* a call whose value was parked in a temporary (scalar `xs.pop()`) is
	 * just that name: discard it explicitly */
	if ((e->kind == TLW0_E_CALL || e->kind == TLW0_E_INLINE) && strchr(v.code, '(') != NULL)
		g_string_append_printf(core, "%s;\n", v.code);
	else
		g_string_append_printf(core, "(void)(%s);\n", v.code);
}

static void
emit_for(
	Em         *em,
	Tlw0Stmt   *s,
	GString    *out
){
	GString *w;
	const gchar *body;
	GString *pro;
	Tlw0Type *it;
	StmtSave save;
	GString *core;

	save = stmt_begin(em);
	core = g_string_new(NULL);
	w = core;
	pro = g_string_new(NULL);
	it = s->iter_ty;
	if (s->range) {
		const gchar *end;
		const gchar *lo;

		g_string_append_printf(em->decls, "%s\n", decl_line(em, s->sym->ty, FALSE, s->sym->c_name));
		lo = emit_val(em, s->expr, WANT_BORROW);
		end = stmt_tmp(em, s->sym->ty, FALSE, "end");
		g_string_append_printf(w, "%s = %s;\n", end, emit_val(em, s->expr2, WANT_BORROW));
		body = emit_block(em, s->body, NULL, NULL, NULL, WANT_ANY);
		g_string_append_printf(w, "for (%s = %s; %s < %s; %s++) %s", s->sym->c_name, lo,
			s->sym->c_name, end, s->sym->c_name, body);
	} else if (it->kind == TLW0_T_ARRAY) {
		const gchar *a;
		const gchar *i;
		Tlw0Symbol *xs;
		Tlw0Symbol *is;

		a = emit_once(em, s->expr);
		i = stmt_tmp_raw(em, "guint", "0", "i");
		xs = s->sym2 != NULL ? s->sym2 : s->sym;
		is = s->sym2 != NULL ? s->sym : NULL;
		if (is != NULL && is->used) {
			g_string_append_printf(em->decls, "%s\n", decl_line(em, is->ty, FALSE, is->c_name));
			g_string_append_printf(pro, "%s = (gint64)%s;\n", is->c_name, i);
		}
		if (xs->used) {
			g_string_append_printf(em->decls, "%s\n", decl_line(em, xs->ty, FALSE, xs->c_name));
			if (tlw0_type_is_pointer(it->elem))
				g_string_append_printf(pro, "%s = (%s)g_ptr_array_index(%s, %s);\n", xs->c_name,
					ctype(em, it->elem, FALSE), a, i);
			else
				g_string_append_printf(pro, "%s = g_array_index(%s, %s, %s);\n", xs->c_name, a,
					ctype(em, it->elem, FALSE), i);
		}
		body = emit_block(em, s->body, pro->str, NULL, NULL, WANT_ANY);
		g_string_append_printf(w, "for (%s = 0; %s < %s->len; %s++) %s", i, i, a, i, body);
	} else if (it->kind == TLW0_T_MAP) {
		const gchar *m;
		const gchar *hi;
		const gchar *k;
		const gchar *v;
		gboolean want_v;

		m = emit_once(em, s->expr);
		hi = stmt_tmp_raw(em, "GHashTableIter", "{ 0 }", "h");
		k = stmt_tmp_raw(em, "gpointer", "NULL", "k");
		want_v = s->sym2 != NULL && s->sym2->used;
		v = want_v ? stmt_tmp_raw(em, "gpointer", "NULL", "v") : NULL;
		if (s->sym->used) {
			g_string_append_printf(em->decls, "%s\n", decl_line(em, s->sym->ty, FALSE, s->sym->c_name));
			if (it->key->kind == TLW0_T_I64)
				g_string_append_printf(pro, "%s = *(gint64 *)%s;\n", s->sym->c_name, k);
			else
				g_string_append_printf(pro, "%s = (const gchar *)%s;\n", s->sym->c_name, k);
		}
		if (want_v) {
			g_string_append_printf(em->decls, "%s\n", decl_line(em, s->sym2->ty, FALSE, s->sym2->c_name));
			if (tlw0_type_is_pointer(it->elem))
				g_string_append_printf(pro, "%s = (%s)%s;\n", s->sym2->c_name, ctype(em, it->elem, FALSE), v);
			else
				g_string_append_printf(pro, "%s = *(%s *)%s;\n", s->sym2->c_name, ctype(em, it->elem, FALSE), v);
		}
		body = emit_block(em, s->body, pro->str, NULL, NULL, WANT_ANY);
		g_string_append_printf(w, "g_hash_table_iter_init(&%s, %s);\nwhile (g_hash_table_iter_next(&%s, &%s, %s)) %s",
			hi, m, hi, k, want_v ? fmt(em, "&%s", v) : "NULL", body);
	} else {
		/* bytes of a string */
		const gchar *str;
		const gchar *i;
		Tlw0Symbol *cs;
		Tlw0Symbol *is;

		str = emit_once(em, s->expr);
		i = stmt_tmp_raw(em, "gsize", "0", "i");
		cs = s->sym2 != NULL ? s->sym2 : s->sym;
		is = s->sym2 != NULL ? s->sym : NULL;
		if (is != NULL && is->used) {
			g_string_append_printf(em->decls, "%s\n", decl_line(em, is->ty, FALSE, is->c_name));
			g_string_append_printf(pro, "%s = (gint64)%s;\n", is->c_name, i);
		}
		if (cs->used) {
			g_string_append_printf(em->decls, "%s\n", decl_line(em, cs->ty, FALSE, cs->c_name));
			g_string_append_printf(pro, "%s = (guint8)%s[%s];\n", cs->c_name, str, i);
		}
		body = emit_block(em, s->body, pro->str, NULL, NULL, WANT_ANY);
		g_string_append_printf(w, "for (%s = 0; %s[%s] != '\\0'; %s++) %s", i, str, i, i, body);
	}
	g_string_free(pro, TRUE);
	/* a for loop always gets its own block so its variables stay local */
	if (em->decls->len == 0)
		g_string_append(em->decls, "/* for */\n");
	stmt_end(em, save, core, out);
	g_string_free(core, TRUE);
}

static void
emit_stmt(
	Em         *em,
	Tlw0Stmt   *s,
	GString    *out
){
	StmtSave save;
	GString *core;

	switch (s->kind) {
	case TLW0_S_FOR:
		emit_for(em, s, out);
		return;
	case TLW0_S_BLOCK:
		g_string_append(out, emit_block(em, s->body, NULL, NULL, NULL, WANT_ANY));
		return;
	case TLW0_S_BREAK:
		g_string_append(out, "break;\n");
		return;
	case TLW0_S_CONTINUE:
		g_string_append(out, "continue;\n");
		return;
	default:
		break;
	}

	save = stmt_begin(em);
	core = g_string_new(NULL);
	switch (s->kind) {
	case TLW0_S_LET: {
		Tlw0Symbol *sym;

		sym = s->sym;
		g_string_append_printf(em->block_decls, "%s\n", decl_line(em, sym->ty, sym->own, sym->c_name));
		g_string_append_printf(core, "%s = %s;\n", sym->c_name,
			emit_val(em, s->expr, sym->own ? WANT_OWN : WANT_BORROW));
		if (!sym->used)
			g_string_append_printf(core, "(void)%s;\n", sym->c_name);
		break;
	}
	case TLW0_S_ASSIGN:
		emit_assign(em, s, core);
		break;
	case TLW0_S_EXPR:
		emit_expr_stmt(em, s->expr, core);
		break;
	case TLW0_S_RETURN:
		emit_return_value(em, s->expr, core);
		break;
	case TLW0_S_IF: {
		const gchar *cond;
		const gchar *then_b;

		cond = emit_val(em, s->expr, WANT_BORROW);
		then_b = emit_block(em, s->body, NULL, NULL, NULL, WANT_ANY);
		g_string_append_printf(core, "if (%s) %s", cond, then_b);
		if (s->else_ != NULL) {
			GString *eb;

			eb = g_string_new(NULL);
			emit_stmt(em, s->else_, eb);
			if (s->else_->kind == TLW0_S_IF && g_str_has_prefix(eb->str, "if ("))
				g_string_append_printf(core, "else %s", eb->str);
			else if (s->else_->kind == TLW0_S_BLOCK)
				g_string_append_printf(core, "else %s", eb->str);
			else
				g_string_append_printf(core, "else {\n%s}\n", eb->str);
			g_string_free(eb, TRUE);
		}
		break;
	}
	case TLW0_S_WHILE: {
		GString *outer_decls;
		GString *outer_pre;
		const gchar *cond;
		const gchar *body;

		/* evaluate the condition in its own context to see if it is simple */
		outer_decls = em->decls;
		outer_pre = em->pre;
		em->decls = g_string_new(NULL);
		em->pre = g_string_new(NULL);
		cond = emit_val(em, s->expr, WANT_BORROW);
		if (em->decls->len == 0 && em->pre->len == 0) {
			g_string_free(em->decls, TRUE);
			g_string_free(em->pre, TRUE);
			em->decls = outer_decls;
			em->pre = outer_pre;
			body = emit_block(em, s->body, NULL, NULL, NULL, WANT_ANY);
			g_string_append_printf(core, "while (%s) %s", cond, body);
		} else {
			const gchar *c;
			GString *pro;

			c = new_tmp(em, "w");
			pro = g_string_new(NULL);
			g_string_append_printf(pro, "{\n%s%s%s = %s;\n}\nif (!%s)\nbreak;\n", em->decls->str,
				em->pre->str, c, cond, c);
			g_string_free(em->decls, TRUE);
			g_string_free(em->pre, TRUE);
			em->decls = outer_decls;
			em->pre = outer_pre;
			g_string_append_printf(em->decls, "gboolean %s = FALSE;\n", c);
			body = emit_block(em, s->body, pro->str, NULL, NULL, WANT_ANY);
			g_string_append_printf(core, "for (;;) %s", body);
			g_string_free(pro, TRUE);
		}
		break;
	}
	default:
		break;
	}
	stmt_end(em, save, core, out);
	g_string_free(core, TRUE);
}

/*
 * emit_block:
 * A C block for a Tallow block. @prologue runs first (loop variables,
 * pattern bindings); with @value_target the trailing value is stored
 * there before the block's locals are freed.
 */
static const gchar *
emit_block(
	Em             *em,
	Tlw0Block      *b,
	const gchar    *prologue,
	Tlw0Expr       *value,
	const gchar    *value_target,
	Want            value_want
){
	GString *saved;
	GString *body;
	GString *out;
	guint i;

	saved = em->block_decls;
	em->block_decls = g_string_new(NULL);
	body = g_string_new(NULL);
	for (i = 0; i < b->stmts->len; i++)
		emit_stmt(em, g_ptr_array_index(b->stmts, i), body);
	if (value != NULL) {
		StmtSave save;
		GString *core;

		save = stmt_begin(em);
		core = g_string_new(NULL);
		if (value_target != NULL && value->ty->kind != TLW0_T_NEVER && value->ty->kind != TLW0_T_UNIT)
			g_string_append_printf(core, "%s = %s;\n", value_target, emit_val(em, value, value_want));
		else
			emit_expr_stmt(em, value, core);
		stmt_end(em, save, core, body);
		g_string_free(core, TRUE);
	}
	out = g_string_new("{\n");
	g_string_append(out, em->block_decls->str);
	if (prologue != NULL)
		g_string_append(out, prologue);
	g_string_append(out, body->str);
	g_string_append(out, "}\n");
	g_string_free(body, TRUE);
	g_string_free(em->block_decls, TRUE);
	em->block_decls = saved;
	return A(em, g_string_free_and_steal(out));
}

/* ---------------------------------------------------------------------------
 * Items
 * ------------------------------------------------------------------------- */

/* the C return type of a function (fallible scalars move to an out param) */
static const gchar *
fn_ret_ctype(
	Em         *em,
	Tlw0Item   *fn
){
	if (fn->fallible && !tlw0_type_is_pointer(fn->ret_ty))
		return "gboolean";
	if (fn->ret_ty->kind == TLW0_T_UNIT)
		return "void";
	return ctype(em, fn->ret_ty, fn->ret_own);
}

static const gchar *
fn_signature(
	Em         *em,
	Tlw0Item   *fn,
	gboolean    proto
){
	GString *s;
	guint i;
	guint n;

	s = g_string_new(NULL);
	g_string_append_printf(s, "%s\n%s(\n", fn_ret_ctype(em, fn), fn->c_name);
	n = fn->params->len + (fn->fallible ? 1 : 0) +
	    (fn->fallible && !tlw0_type_is_pointer(fn->ret_ty) && fn->ret_ty->kind != TLW0_T_UNIT ? 1 : 0);
	if (n == 0)
		g_string_append(s, "void\n");
	for (i = 0; i < fn->params->len; i++) {
		Tlw0Param *prm;
		const gchar *pname;

		prm = g_ptr_array_index(fn->params, i);
		pname = prm->sym != NULL ? prm->sym->c_name : prm->name;
		if (tlw0_is_c_reserved(pname) && prm->sym == NULL)
			pname = fmt(em, "%s_", pname);
		g_string_append_printf(s, "%s%s\n", cdecl_var(em, prm->ty, prm->own, pname),
			i + 1 < n ? "," : "");
	}
	if (fn->fallible && !tlw0_type_is_pointer(fn->ret_ty) && fn->ret_ty->kind != TLW0_T_UNIT)
		g_string_append_printf(s, "%s,\n", cdecl_var(em, fn->ret_ty, FALSE, "*out_result"));
	if (fn->fallible)
		g_string_append(s, "GError **error\n");
	g_string_append(s, proto ? ");\n" : "){\n");
	return A(em, g_string_free_and_steal(s));
}

/* gtk-doc comment from the signature: the public API documentation */
static const gchar *
fn_doc(
	Em         *em,
	Tlw0Item   *fn
){
	GString *s;
	guint i;

	s = g_string_new("/*\n");
	g_string_append_printf(s, " * %s:\n", fn->c_name);
	for (i = 0; i < fn->params->len; i++) {
		Tlw0Param *prm;
		g_autofree gchar *tn = NULL;

		prm = g_ptr_array_index(fn->params, i);
		tn = tlw0_type_name(prm->ty);
		if (tlw0_type_is_pointer(prm->ty))
			g_string_append_printf(s, " * @%s: (transfer %s)%s: a `%s`\n", prm->sym != NULL ? prm->sym->c_name : prm->name,
				prm->own ? "full" : "none", prm->ty->nullable ? " (nullable)" : "", tn);
		else
			g_string_append_printf(s, " * @%s: a `%s`\n", prm->sym != NULL ? prm->sym->c_name : prm->name, tn);
	}
	if (fn->fallible && !tlw0_type_is_pointer(fn->ret_ty) && fn->ret_ty->kind != TLW0_T_UNIT)
		g_string_append(s, " * @out_result: (out): the result on success\n");
	if (fn->fallible)
		g_string_append(s, " * @error: return location for a #GError\n");
	g_string_append_printf(s, " *\n * Defined at %s:%d.\n", fn->loc.src != NULL ? fn->loc.src->path : "?",
		fn->loc.line);
	if (fn->ret_ty->kind != TLW0_T_UNIT || fn->fallible) {
		g_autofree gchar *tn = tlw0_type_name(fn->ret_ty);

		if (fn->fallible && !tlw0_type_is_pointer(fn->ret_ty))
			g_string_append(s, " *\n * Returns: %TRUE on success, %FALSE with @error set\n");
		else if (tlw0_type_is_pointer(fn->ret_ty))
			g_string_append_printf(s, " *\n * Returns: (transfer %s)%s: a `%s`\n", fn->ret_own ? "full" : "none",
				fn->ret_ty->nullable || fn->fallible ? " (nullable)" : "", tn);
		else
			g_string_append_printf(s, " *\n * Returns: a `%s`\n", tn);
	}
	g_string_append(s, " */\n");
	return A(em, g_string_free_and_steal(s));
}

static void
emit_fn(
	Em         *em,
	Tlw0Item   *fn,
	GString    *out
){
	GString *pro;
	const gchar *body;
	guint i;

	em->fn = fn;
	em->tmp = 0;
	em->uses_err = FALSE;
	pro = g_string_new(NULL);
	g_string_append(out, fn_doc(em, fn));
	g_string_append(out, fn_signature(em, fn, FALSE));
	/* own parameters move into self-freeing locals */
	for (i = 0; i < fn->params->len; i++) {
		Tlw0Param *prm;

		prm = g_ptr_array_index(fn->params, i);
		if (prm->sym == NULL)
			continue;
		if (!prm->sym->used) {
			g_string_append_printf(pro, "(void)%s;\n", prm->sym->c_name);
			if (prm->own) {
				/* still owned: free it */
				const gchar *ff;

				ff = free_fn(em, prm->ty);
				if (ff != NULL)
					g_string_append_printf(pro, "%s(%s);\n", ff, prm->sym->c_name);
			}
			continue;
		}
		if (prm->own) {
			gchar *local;

			local = fmt(em, "%s_owned", prm->sym->c_name);
			g_string_append_printf(em->decls, "%s\n", decl_line(em, prm->ty, TRUE, local));
			g_string_append_printf(pro, "%s = %s;\n", local, prm->sym->c_name);
			prm->sym->c_name = local;
		}
	}
	body = emit_block(em, fn->body, NULL, NULL, NULL, WANT_ANY);
	/* splice: decls of own-param locals and tlw_err go first */
	{
		GString *head;

		head = g_string_new(NULL);
		g_string_append(head, em->decls->str);
		if (em->uses_err)
			g_string_append(head, "GError *tlw_err = NULL;\n");
		g_string_append(head, pro->str);
		g_string_truncate(em->decls, 0);
		if (head->len > 0) {
			g_string_append(head, body);
			body = A(em, g_string_free_and_steal(head));
		} else {
			g_string_free(head, TRUE);
		}
	}
	/* body is "{\n...}\n": print without its outer braces after the "){" */
	{
		gsize n;
		gboolean ends_return;

		n = strlen(body);
		/* find the stmts between the first "{\n" and the final "}\n" */
		if (g_str_has_prefix(body, "{\n")) {
			g_string_append_len(out, body + 2, (gssize)(n - 2 - 2));
		} else {
			/* head was spliced before the block: keep the block nested */
			g_string_append(out, body);
		}
		ends_return = fn->body->stmts->len > 0 &&
		              ((Tlw0Stmt *)g_ptr_array_index(fn->body->stmts, fn->body->stmts->len - 1))->kind == TLW0_S_RETURN;
		if (fn->fallible && fn->ret_ty->kind == TLW0_T_UNIT && !ends_return)
			g_string_append(out, "return TRUE;\n");
		else if (fn->ret_ty->kind != TLW0_T_UNIT && !ends_return)
			g_string_append(out, "tlw_unreachable();\n");
	}
	g_string_append(out, "}\n\n");
	g_string_free(pro, TRUE);
	em->fn = NULL;
}

static void
emit_struct_helpers(
	Em         *em,
	Tlw0Item   *it,
	GString    *protos,
	GString    *defs
){
	GString *sig;
	guint i;

	/* constructor */
	sig = g_string_new(NULL);
	g_string_append_printf(sig, "%s *\n%s_new(\n", it->c_name, it->c_snake);
	if (it->fields->len == 0)
		g_string_append(sig, "void\n");
	for (i = 0; i < it->fields->len; i++) {
		Tlw0Field *f;

		f = g_ptr_array_index(it->fields, i);
		g_string_append_printf(sig, "%s%s\n", cdecl_var(em, f->ty, f->own, member(em, f->name)),
			i + 1 < it->fields->len ? "," : "");
	}
	g_string_append_printf(protos, "%s);\n", sig->str);
	g_string_append_printf(defs, "/*\n * %s_new:\n *\n * Generated constructor for `%s`; owned fields are taken over.\n *\n"
		" * Returns: (transfer full): a new `%s`\n */\n%s){\n%s *self;\n\nself = g_new0(%s, 1);\n",
		it->c_snake, it->name, it->name, sig->str, it->c_name, it->c_name);
	for (i = 0; i < it->fields->len; i++) {
		Tlw0Field *f;

		f = g_ptr_array_index(it->fields, i);
		g_string_append_printf(defs, "self->%s = %s;\n", member(em, f->name), member(em, f->name));
	}
	g_string_append(defs, "return self;\n}\n\n");
	g_string_free(sig, TRUE);

	/* free */
	g_string_append_printf(protos, "void\n%s_free(\n%s *self\n);\n", it->c_snake, it->c_name);
	g_string_append_printf(defs, "/*\n * %s_free:\n * @self: (transfer full) (nullable): a `%s`\n *\n"
		" * Generated destructor: frees the owned fields, then @self.\n */\nvoid\n%s_free(\n%s *self\n){\n"
		"if (self == NULL)\nreturn;\n", it->c_snake, it->name, it->c_snake, it->c_name);
	for (i = 0; i < it->fields->len; i++) {
		Tlw0Field *f;
		const gchar *ff;

		f = g_ptr_array_index(it->fields, i);
		if (!f->own)
			continue;
		ff = free_fn(em, f->ty);
		if (ff != NULL)
			g_string_append_printf(defs, "g_clear_pointer(&self->%s, %s);\n", member(em, f->name), ff);
	}
	g_string_append(defs, "g_free(self);\n}\n\n");
	g_string_append_printf(protos, "G_DEFINE_AUTOPTR_CLEANUP_FUNC(%s, %s_free)\n\n", it->c_name, it->c_snake);
}

static void
emit_sum_helpers(
	Em         *em,
	Tlw0Item   *it,
	GString    *protos,
	GString    *defs
){
	guint i;
	guint j;

	for (i = 0; i < it->variants->len; i++) {
		Tlw0Variant *v;
		GString *sig;
		const gchar *vs;

		v = g_ptr_array_index(it->variants, i);
		vs = snake(em, v->name);
		sig = g_string_new(NULL);
		g_string_append_printf(sig, "%s *\n%s_new_%s(\n", it->c_name, it->c_snake, vs);
		if (v->fields->len == 0)
			g_string_append(sig, "void\n");
		for (j = 0; j < v->fields->len; j++) {
			Tlw0Field *f;

			f = g_ptr_array_index(v->fields, j);
			g_string_append_printf(sig, "%s%s\n", cdecl_var(em, f->ty, f->own, member(em, f->name)),
				j + 1 < v->fields->len ? "," : "");
		}
		g_string_append_printf(protos, "%s);\n", sig->str);
		g_string_append_printf(defs, "/*\n * %s_new_%s:\n *\n * Generated constructor for `%s.%s`.\n *\n"
			" * Returns: (transfer full): a new `%s`\n */\n%s){\n%s *self;\n\nself = g_new0(%s, 1);\nself->tag = %s_%s;\n",
			it->c_snake, vs, it->name, v->name, it->name, sig->str, it->c_name, it->c_name, it->c_upper,
			upper(em, vs));
		for (j = 0; j < v->fields->len; j++) {
			Tlw0Field *f;

			f = g_ptr_array_index(v->fields, j);
			g_string_append_printf(defs, "self->u.%s.%s = %s;\n", member(em, vs), member(em, f->name),
				member(em, f->name));
		}
		g_string_append(defs, "return self;\n}\n\n");
		g_string_free(sig, TRUE);
	}
	g_string_append_printf(protos, "void\n%s_free(\n%s *self\n);\n", it->c_snake, it->c_name);
	g_string_append_printf(defs, "/*\n * %s_free:\n * @self: (transfer full) (nullable): a `%s`\n *\n"
		" * Generated destructor: frees the owned fields of the active variant.\n */\nvoid\n%s_free(\n%s *self\n){\n"
		"if (self == NULL)\nreturn;\nswitch (self->tag) {\n", it->c_snake, it->name, it->c_snake, it->c_name);
	for (i = 0; i < it->variants->len; i++) {
		Tlw0Variant *v;
		const gchar *vs;

		v = g_ptr_array_index(it->variants, i);
		vs = snake(em, v->name);
		g_string_append_printf(defs, "case %s_%s:\n", it->c_upper, upper(em, vs));
		for (j = 0; j < v->fields->len; j++) {
			Tlw0Field *f;
			const gchar *ff;

			f = g_ptr_array_index(v->fields, j);
			if (!f->own)
				continue;
			ff = free_fn(em, f->ty);
			if (ff != NULL)
				g_string_append_printf(defs, "g_clear_pointer(&self->u.%s.%s, %s);\n", member(em, vs),
					member(em, f->name), ff);
		}
		g_string_append(defs, "break;\n");
	}
	g_string_append(defs, "}\ng_free(self);\n}\n\n");
	g_string_append_printf(protos, "G_DEFINE_AUTOPTR_CLEANUP_FUNC(%s, %s_free)\n\n", it->c_name, it->c_snake);
}

static void
emit_types(
	Em         *em,
	GString    *enums,
	GString    *types
){
	guint i;
	guint j;
	guint k;

	for (i = 0; i < em->prog->modules->len; i++) {
		Tlw0Module *m;

		m = g_ptr_array_index(em->prog->modules, i);
		for (j = 0; j < m->items->len; j++) {
			Tlw0Item *it;

			it = g_ptr_array_index(m->items, j);
			if (it->kind == TLW0_I_SUM) {
				GString *tags;

				tags = g_string_new(NULL);
				for (k = 0; k < it->variants->len; k++) {
					Tlw0Variant *v;

					v = g_ptr_array_index(it->variants, k);
					g_string_append_printf(tags, "%s_%s%s\n", it->c_upper, upper(em, snake(em, v->name)),
						k + 1 < it->variants->len ? "," : "");
				}
				if (it->is_enum) {
					g_string_append_printf(enums, "/* %s (%s:%d) */\ntypedef enum\n{\n%s} %s;\n\n", it->name,
						it->loc.src->path, it->loc.line, tags->str, it->c_name);
				} else {
					g_string_append_printf(enums, "typedef enum\n{\n%s} %sTag;\n\n", tags->str, it->c_name);
					/* forward typedef first: types may refer to each other in any order */
					g_string_append_printf(enums, "typedef struct _%s %s;\n", it->c_name, it->c_name);
					g_string_append_printf(types, "/* %s (%s:%d) */\nstruct _%s\n{\n%sTag tag;\nunion\n{\n",
						it->name, it->loc.src->path, it->loc.line, it->c_name, it->c_name);
					for (k = 0; k < it->variants->len; k++) {
						Tlw0Variant *v;
						guint f;

						v = g_ptr_array_index(it->variants, k);
						if (v->fields->len == 0)
							continue;
						g_string_append(types, "struct\n{\n");
						for (f = 0; f < v->fields->len; f++) {
							Tlw0Field *fd;

							fd = g_ptr_array_index(v->fields, f);
							g_string_append_printf(types, "%s;\n", cdecl_var(em, fd->ty, fd->own, member(em, fd->name)));
						}
						g_string_append_printf(types, "} %s;\n", member(em, snake(em, v->name)));
					}
					g_string_append(types, "} u;\n};\n\n");
				}
				g_string_free(tags, TRUE);
			} else if (it->kind == TLW0_I_STRUCT) {
				g_string_append_printf(enums, "typedef struct _%s %s;\n", it->c_name, it->c_name);
				g_string_append_printf(types, "/* %s (%s:%d) */\nstruct _%s\n{\n", it->name,
					it->loc.src->path, it->loc.line, it->c_name);
				if (it->fields->len == 0)
					g_string_append(types, "gchar tlw_empty;\n");
				for (k = 0; k < it->fields->len; k++) {
					Tlw0Field *fd;

					fd = g_ptr_array_index(it->fields, k);
					g_string_append_printf(types, "%s;\n", cdecl_var(em, fd->ty, fd->own, member(em, fd->name)));
				}
				g_string_append(types, "};\n\n");
			} else if (it->kind == TLW0_I_EXTERN_TYPE && it->free_fn != NULL) {
				g_string_append_printf(enums, "static inline void\ntlw_cleanup_%s(\n%s **p\n){\nif (*p != NULL)\n%s(*p);\n}\n\n",
					it->name, it->c_name, it->free_fn);
			}
		}
	}
	/* optionals of enums */
	for (i = 0; i < em->prog->opt_enums->len; i++) {
		Tlw0Item *it;

		it = g_ptr_array_index(em->prog->opt_enums, i);
		g_string_append_printf(enums,
			"typedef struct { gboolean has; %s val; } %sOpt;\n"
			"static inline %sOpt %s_opt_some(%s v) { %sOpt o; o.has = TRUE; o.val = v; return o; }\n"
			"static inline %sOpt %s_opt_none(void) { %sOpt o; o.has = FALSE; o.val = (%s)0; return o; }\n\n",
			it->c_name, it->c_name, it->c_name, it->c_snake, it->c_name, it->c_name,
			it->c_name, it->c_snake, it->c_name, it->c_name);
	}
}

/*
 * reindent:
 * Re-indent generated C with tabs. Depth is the number of open braces
 * plus open parentheses (multi-line parameter lists); a line that starts
 * by closing either is printed one level out. The single statement after
 * a brace-less `if (...)`, `else`, `for (...)` or `while (...)` gets one
 * extra level. Strings, character literals and comments are skipped when
 * counting; comment continuation lines keep their leading space.
 */
static gchar *
reindent(
	const gchar    *src,
	const gchar    *out_name
){
	GString *out;
	gchar **lines;
	gint depth;
	gint lineno;
	guint i;
	gboolean in_comment;
	gboolean hang;

	out = g_string_new(NULL);
	lines = g_strsplit(src, "\n", -1);
	depth = 0;
	lineno = 1;
	in_comment = FALSE;
	hang = FALSE;
	for (i = 0; lines[i] != NULL; i++) {
		const gchar *l;
		const gchar *p;
		gint delta;
		gint lead_close;
		gboolean leading;
		gboolean was_comment;
		gint d;
		gint k;
		gsize len;

		if (lines[i + 1] == NULL && lines[i][0] == '\0')
			break;
		l = lines[i];
		while (*l == ' ' || *l == '\t')
			l++;
		if (strcmp(l, "/*TLW_LINE_RESTORE*/") == 0) {
			g_string_append_printf(out, "#line %d \"%s\"\n", lineno + 1, out_name != NULL ? out_name : "out.c");
			lineno++;
			continue;
		}
		was_comment = in_comment;
		delta = 0;
		lead_close = 0;
		leading = TRUE;
		for (p = l; *p != '\0'; p++) {
			if (in_comment) {
				if (p[0] == '*' && p[1] == '/') {
					in_comment = FALSE;
					p++;
				}
				continue;
			}
			if (p[0] == '/' && p[1] == '*') {
				in_comment = TRUE;
				p++;
				continue;
			}
			if (*p == '"' || *p == '\'') {
				gchar q;

				q = *p++;
				while (*p != '\0' && *p != q) {
					if (*p == '\\' && p[1] != '\0')
						p++;
					p++;
				}
				leading = FALSE;
				if (*p == '\0')
					break;
				continue;
			}
			if (*p == '{' || *p == '(') {
				delta++;
				leading = FALSE;
			} else if (*p == '}' || *p == ')') {
				if (leading)
					lead_close++;
				else
					delta--;
			} else if (*p != ' ' && *p != '\t') {
				leading = FALSE;
			}
		}
		d = depth - lead_close;
		if (g_str_has_prefix(l, "case ") || g_str_has_prefix(l, "default:"))
			d--;
		if (hang && l[0] != '{' && l[0] != '\0')
			d++;
		if (d < 0)
			d = 0;
		if (l[0] == '#' || l[0] == '\0') {
			g_string_append(out, l);
		} else {
			for (k = 0; k < d; k++)
				g_string_append_c(out, '\t');
			if (was_comment && l[0] == '*')
				g_string_append_c(out, ' ');
			g_string_append(out, l);
		}
		g_string_append_c(out, '\n');
		lineno++;
		depth = depth - lead_close + delta;
		if (depth < 0)
			depth = 0;
		/* a brace-less control line indents exactly the next line */
		len = strlen(l);
		hang = !was_comment && len > 0 && delta == 0 && lead_close == 0 &&
		       ((l[len - 1] == ')' && (g_str_has_prefix(l, "if (") || g_str_has_prefix(l, "else if (") ||
		                               g_str_has_prefix(l, "for (") || g_str_has_prefix(l, "while ("))) ||
		        strcmp(l, "else") == 0);
	}
	g_strfreev(lines);
	return g_string_free_and_steal(out);
}


static void
emit_main_wrapper(
	Em         *em,
	GString    *out
){
	Tlw0Item *fn;
	gboolean has_args;
	gboolean scalar;

	fn = em->prog->main_fn;
	has_args = fn->params->len == 1;
	scalar = fn->ret_ty->kind != TLW0_T_UNIT;
	g_string_append(out, "int\nmain(\nint argc,\nchar **argv\n){\n");
	if (has_args)
		g_string_append(out, "g_autoptr(GPtrArray) args = NULL;\n");
	if (fn->fallible) {
		g_string_append(out, "g_autoptr(GError) error = NULL;\n");
		if (scalar)
			g_string_append_printf(out, "%s status = 0;\n", ctype(em, fn->ret_ty, FALSE));
	}
	g_string_append(out, "\n");
	if (has_args)
		g_string_append(out, "args = tlw_args_new(argc, argv);\n");
	else
		g_string_append(out, "(void)argc;\n");
	if (!fn->fallible)
		g_string_append(out, "(void)argv;\n");
	if (fn->fallible) {
		g_string_append_printf(out, "if (!%s(%s%s&error)) {\ntlw_report_error(argv[0], error);\nreturn 1;\n}\n",
			fn->c_name, has_args ? "args, " : "", scalar ? "&status, " : "");
		g_string_append(out, scalar ? "return (int)status;\n" : "return 0;\n");
	} else if (scalar) {
		g_string_append_printf(out, "return (int)%s(%s);\n", fn->c_name, has_args ? "args" : "");
	} else {
		g_string_append_printf(out, "%s(%s);\nreturn 0;\n", fn->c_name, has_args ? "args" : "");
	}
	g_string_append(out, "}\n");
}

gchar *
tlw0_emit_program(
	Tlw0Program            *prog,
	const Tlw0EmitOptions  *opts
){
	Em em;
	GString *out;
	GString *enums;
	GString *types;
	GString *protos;
	GString *helpers;
	GString *consts;
	GString *fns;
	GHashTable *includes;
	GPtrArray *inc_list;
	guint i;
	guint j;
	gchar *result;

	memset(&em, 0, sizeof(em));
	em.prog = prog;
	em.opts = opts;
	em.arena = prog->arena;
	em.decls = g_string_new(NULL);
	em.pre = g_string_new(NULL);
	em.inline_fns = g_string_new(NULL);
	enums = g_string_new(NULL);
	types = g_string_new(NULL);
	protos = g_string_new(NULL);
	helpers = g_string_new(NULL);
	consts = g_string_new(NULL);
	fns = g_string_new(NULL);
	includes = g_hash_table_new(g_str_hash, g_str_equal);
	inc_list = g_ptr_array_new();

	emit_types(&em, enums, types);
	for (i = 0; i < prog->modules->len; i++) {
		Tlw0Module *m;

		m = g_ptr_array_index(prog->modules, i);
		for (j = 0; j < m->items->len; j++) {
			Tlw0Item *it;

			it = g_ptr_array_index(m->items, j);
			switch (it->kind) {
			case TLW0_I_STRUCT:
				emit_struct_helpers(&em, it, protos, helpers);
				break;
			case TLW0_I_SUM:
				if (!it->is_enum)
					emit_sum_helpers(&em, it, protos, helpers);
				break;
			case TLW0_I_INCLUDE:
				if (!g_hash_table_contains(includes, it->cname)) {
					g_hash_table_add(includes, it->cname);
					g_ptr_array_add(inc_list, it->cname);
				}
				break;
			case TLW0_I_CONST: {
				Tlw0Expr *v;
				CVal cvv;

				v = it->const_value;
				cvv = emit_raw(&em, v);
				if (it->ty->kind == TLW0_T_STR)
					g_string_append_printf(consts, "const gchar *const %s = %s;\n", it->c_name, cvv.code);
				else
					g_string_append_printf(consts, "const %s %s = %s;\n", ctype(&em, it->ty, FALSE), it->c_name,
						cvv.code);
				break;
			}
			default:
				break;
			}
		}
	}
	for (i = 0; i < prog->modules->len; i++) {
		Tlw0Module *m;

		m = g_ptr_array_index(prog->modules, i);
		for (j = 0; j < m->items->len; j++) {
			Tlw0Item *it;

			it = g_ptr_array_index(m->items, j);
			if (it->kind != TLW0_I_FN)
				continue;
			g_string_append(protos, fn_signature(&em, it, TRUE));
		}
	}
	for (i = 0; i < prog->modules->len; i++) {
		Tlw0Module *m;

		m = g_ptr_array_index(prog->modules, i);
		for (j = 0; j < m->items->len; j++) {
			Tlw0Item *it;

			it = g_ptr_array_index(m->items, j);
			if (it->kind == TLW0_I_FN)
				emit_fn(&em, it, fns);
		}
	}

	out = g_string_new(NULL);
	g_string_append_printf(out,
		"/* Generated by tallow0 from %s. Do not edit. */\n"
		"/* TALLOW: Tallow Ain't Like Lame Obsolete Wrappers. */\n\n",
		prog->root->src->path);
	g_string_append(out, "#include <tallow-rt.h>\n");
	for (i = 0; i < inc_list->len; i++) {
		const gchar *h;

		h = g_ptr_array_index(inc_list, i);
		if (h[0] == '<')
			g_string_append_printf(out, "#include %s\n", h);
		else
			g_string_append_printf(out, "#include <%s>\n", h);
	}
	g_string_append(out, "\n");
	if (enums->len > 0)
		g_string_append_printf(out, "/* ---- enums, tags and forward declarations ---- */\n\n%s\n", enums->str);
	if (types->len > 0)
		g_string_append_printf(out, "/* ---- types ---- */\n\n%s", types->str);
	if (protos->len > 0)
		g_string_append_printf(out, "/* ---- prototypes ---- */\n\n%s\n", protos->str);
	if (consts->len > 0)
		g_string_append_printf(out, "/* ---- constants ---- */\n\n%s\n", consts->str);
	if (em.inline_fns->len > 0)
		g_string_append_printf(out, "/* ---- inline blocks ---- */\n\n%s", em.inline_fns->str);
	if (helpers->len > 0)
		g_string_append_printf(out, "/* ---- generated helpers ---- */\n\n%s", helpers->str);
	if (fns->len > 0)
		g_string_append_printf(out, "/* ---- functions ---- */\n\n%s", fns->str);
	if (prog->main_fn != NULL)
		emit_main_wrapper(&em, out);

	result = reindent(out->str, opts->out_name);
	g_string_free(out, TRUE);
	g_string_free(enums, TRUE);
	g_string_free(types, TRUE);
	g_string_free(protos, TRUE);
	g_string_free(helpers, TRUE);
	g_string_free(consts, TRUE);
	g_string_free(fns, TRUE);
	g_string_free(em.decls, TRUE);
	g_string_free(em.pre, TRUE);
	g_string_free(em.inline_fns, TRUE);
	g_hash_table_unref(includes);
	g_ptr_array_unref(inc_list);
	return result;
}
