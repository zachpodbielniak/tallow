/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw0-check.c - loading, name resolution and type checking for tallow0.
 *
 * Ownership in the subset is checked at the type level only: every slot
 * (local, parameter, field, return, container element) is either owning
 * or borrowing, and every expression has a mode (owned, borrowed, own
 * local, literal, value). Moving a borrowed value into an owning slot or
 * letting a borrow of a temporary escape its statement is an error. Flow
 * checks (use after move) belong to tallowc's ownership checker (0.4.0).
 */

#include "tlw0-check.h"
#include "tlw0-parser.h"

#include <string.h>

/* ---------------------------------------------------------------------------
 * Program
 * ------------------------------------------------------------------------- */

static Tlw0Type *
mk_type(
	Tlw0Program    *prog,
	Tlw0TypeKind    kind
){
	Tlw0Type *t;

	t = TLW0_NEW(prog->arena, Tlw0Type);
	t->kind = kind;
	return t;
}

Tlw0Program *
tlw0_program_new(
	Tlw0Arena  *arena,
	Tlw0Diag   *diag
){
	Tlw0Program *prog;

	prog = g_new0(Tlw0Program, 1);
	prog->arena = arena;
	prog->diag = diag;
	prog->search = g_ptr_array_new_with_free_func(g_free);
	prog->modules = g_ptr_array_new();
	prog->by_name = g_hash_table_new(g_str_hash, g_str_equal);
	prog->c_globals = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	prog->opt_enums = g_ptr_array_new();
	prog->t_error = mk_type(prog, TLW0_T_ERROR);
	prog->t_unit = mk_type(prog, TLW0_T_UNIT);
	prog->t_never = mk_type(prog, TLW0_T_NEVER);
	prog->t_bool = mk_type(prog, TLW0_T_BOOL);
	prog->t_i64 = mk_type(prog, TLW0_T_I64);
	prog->t_u8 = mk_type(prog, TLW0_T_U8);
	prog->t_int = mk_type(prog, TLW0_T_INT);
	prog->t_f64 = mk_type(prog, TLW0_T_F64);
	prog->t_str = mk_type(prog, TLW0_T_STR);
	prog->t_gerror = mk_type(prog, TLW0_T_GERROR);
	return prog;
}

void
tlw0_program_free(
	Tlw0Program    *prog
){
	guint i;

	if (prog == NULL)
		return;
	for (i = 0; i < prog->modules->len; i++) {
		Tlw0Module *m;

		m = g_ptr_array_index(prog->modules, i);
		if (m->names != NULL)
			g_hash_table_unref(m->names);
	}
	g_ptr_array_unref(prog->search);
	g_ptr_array_unref(prog->modules);
	g_hash_table_unref(prog->by_name);
	g_hash_table_unref(prog->c_globals);
	g_ptr_array_unref(prog->opt_enums);
	g_free(prog);
}

void
tlw0_program_add_search_dir(
	Tlw0Program    *prog,
	const gchar    *dir
){
	g_ptr_array_add(prog->search, g_strdup(dir));
}

static Tlw0Module *
load_file(
	Tlw0Program    *prog,
	const gchar    *path,
	const Tlw0Loc  *from
){
	Tlw0Source *src;
	gchar *text;
	gsize len;
	g_autoptr(GError) error = NULL;

	if (!g_file_get_contents(path, &text, &len, &error)) {
		tlw0_diag_error(prog->diag, from, "E0802", "cannot read %s: %s", path, error->message);
		return NULL;
	}
	src = TLW0_NEW(prog->arena, Tlw0Source);
	src->path = tlw0_arena_strdup(prog->arena, path);
	src->text = tlw0_arena_take(prog->arena, text);
	src->len = len;
	return tlw0_parse_module(prog->arena, src, prog->diag);
}

/* find `a.b.c` as a/b/c.tlw on the search path */
static gchar *
find_module_file(
	Tlw0Program    *prog,
	const gchar    *dotted
){
	g_autofree gchar *rel = NULL;
	gchar *p;
	guint i;

	rel = g_strdup_printf("%s.tlw", dotted);
	for (p = rel; *p != '\0'; p++)
		if (*p == '.' && strcmp(p, ".tlw") != 0)
			*p = '/';
	for (i = 0; i < prog->search->len; i++) {
		gchar *cand;

		cand = g_build_filename(g_ptr_array_index(prog->search, i), rel, NULL);
		if (g_file_test(cand, G_FILE_TEST_IS_REGULAR))
			return cand;
		g_free(cand);
	}
	return NULL;
}

static void
register_module(
	Tlw0Program    *prog,
	Tlw0Module     *m
){
	g_ptr_array_add(prog->modules, m);
	if (m->name != NULL)
		g_hash_table_insert(prog->by_name, m->name, m);
}

static Tlw0Module *
import_module(
	Tlw0Program    *prog,
	const gchar    *dotted,
	const Tlw0Loc  *loc
){
	Tlw0Module *m;
	g_autofree gchar *path = NULL;

	m = g_hash_table_lookup(prog->by_name, dotted);
	if (m != NULL)
		return m;
	path = find_module_file(prog, dotted);
	if (path == NULL) {
		tlw0_diag_error(prog->diag, loc, "E0303", "module `%s` not found on the search path", dotted);
		return NULL;
	}
	m = load_file(prog, path, loc);
	if (m == NULL)
		return NULL;
	if (m->name == NULL || strcmp(m->name, dotted) != 0) {
		tlw0_diag_error(prog->diag, &m->loc, "E0309",
			"%s is imported as `%s` but declares `module %s;`",
			path, dotted, m->name != NULL ? m->name : "(none)");
		m->name = tlw0_arena_strdup(prog->arena, dotted);
	}
	register_module(prog, m);
	return m;
}

gboolean
tlw0_program_load(
	Tlw0Program    *prog,
	const gchar    *path,
	gboolean        use_prelude
){
	Tlw0Module *root;
	g_autofree gchar *dir = NULL;
	guint i;

	root = load_file(prog, path, NULL);
	if (root == NULL)
		return FALSE;
	/* the root file's own directory is searched first */
	dir = g_path_get_dirname(path);
	g_ptr_array_insert(prog->search, 0, g_strdup(dir));
	prog->root = root;
	register_module(prog, root);

	/* breadth-first over imports; prog->modules grows as we go */
	for (i = 0; i < prog->modules->len; i++) {
		Tlw0Module *m;
		guint j;

		m = g_ptr_array_index(prog->modules, i);
		for (j = 0; j < m->imports->len; j++) {
			Tlw0Import *imp;

			imp = g_ptr_array_index(m->imports, j);
			imp->module = import_module(prog, imp->path, &imp->loc);
		}
	}
	if (use_prelude) {
		Tlw0Loc none;

		memset(&none, 0, sizeof(none));
		prog->prelude = g_hash_table_lookup(prog->by_name, "tallow.prelude");
		if (prog->prelude == NULL)
			prog->prelude = import_module(prog, "tallow.prelude", &none);
		if (prog->prelude != NULL)
			prog->prelude->is_prelude = TRUE;
	}
	return prog->diag->errors == 0;
}

/* ---------------------------------------------------------------------------
 * Types
 * ------------------------------------------------------------------------- */

gboolean
tlw0_type_is_int(
	const Tlw0Type *t
){
	return t->kind >= TLW0_T_I8 && t->kind <= TLW0_T_INT;
}

gboolean
tlw0_type_is_float(
	const Tlw0Type *t
){
	return t->kind == TLW0_T_F32 || t->kind == TLW0_T_F64;
}

gboolean
tlw0_type_is_pointer(
	const Tlw0Type *t
){
	switch (t->kind) {
	case TLW0_T_STR:
	case TLW0_T_ARRAY:
	case TLW0_T_MAP:
	case TLW0_T_STRUCT:
	case TLW0_T_SUM:
	case TLW0_T_EXTERN:
	case TLW0_T_GERROR:
		return TRUE;
	default:
		return FALSE;
	}
}

gboolean
tlw0_type_is_scalar(
	const Tlw0Type *t
){
	return tlw0_type_is_int(t) || tlw0_type_is_float(t) || t->kind == TLW0_T_BOOL ||
	       t->kind == TLW0_T_ENUM;
}

gboolean
tlw0_type_equal(
	const Tlw0Type *a,
	const Tlw0Type *b
){
	if (a == b)
		return TRUE;
	if (a->kind != b->kind || a->nullable != b->nullable)
		return FALSE;
	switch (a->kind) {
	case TLW0_T_ARRAY:
		return a->elem_own == b->elem_own && tlw0_type_equal(a->elem, b->elem);
	case TLW0_T_MAP:
		return a->elem_own == b->elem_own && tlw0_type_equal(a->elem, b->elem) &&
		       tlw0_type_equal(a->key, b->key);
	case TLW0_T_STRUCT:
	case TLW0_T_SUM:
	case TLW0_T_ENUM:
	case TLW0_T_EXTERN:
		return a->item == b->item;
	default:
		return TRUE;
	}
}

static const gchar *
prim_name(
	Tlw0TypeKind    k
){
	switch (k) {
	case TLW0_T_ERROR: return "<error>";
	case TLW0_T_UNIT: return "()";
	case TLW0_T_NEVER: return "never";
	case TLW0_T_BOOL: return "bool";
	case TLW0_T_I8: return "i8";
	case TLW0_T_I16: return "i16";
	case TLW0_T_I32: return "i32";
	case TLW0_T_I64: return "i64";
	case TLW0_T_U8: return "u8";
	case TLW0_T_U16: return "u16";
	case TLW0_T_U32: return "u32";
	case TLW0_T_U64: return "u64";
	case TLW0_T_INT: return "int";
	case TLW0_T_F32: return "f32";
	case TLW0_T_F64: return "f64";
	case TLW0_T_STR: return "str";
	case TLW0_T_GERROR: return "GError";
	default: return NULL;
	}
}

gchar *
tlw0_type_name(
	const Tlw0Type *t
){
	GString *s;

	s = g_string_new(t->nullable ? "?" : "");
	switch (t->kind) {
	case TLW0_T_ARRAY: {
		g_autofree gchar *e = tlw0_type_name(t->elem);

		g_string_append_printf(s, "[%s%s]",
			tlw0_type_is_pointer(t->elem) && !t->elem_own ? "borrow " : "", e);
		break;
	}
	case TLW0_T_MAP: {
		g_autofree gchar *k = tlw0_type_name(t->key);
		g_autofree gchar *v = tlw0_type_name(t->elem);

		g_string_append_printf(s, "{%s: %s%s}", k,
			tlw0_type_is_pointer(t->elem) && !t->elem_own ? "borrow " : "", v);
		break;
	}
	case TLW0_T_STRUCT:
	case TLW0_T_SUM:
	case TLW0_T_ENUM:
	case TLW0_T_EXTERN:
		g_string_append(s, t->item->name);
		break;
	default:
		g_string_append(s, prim_name(t->kind));
	}
	return g_string_free_and_steal(s);
}

Tlw0Type *
tlw0_type_strip_null(
	Tlw0Program    *prog,
	Tlw0Type       *t
){
	Tlw0Type *c;

	if (!t->nullable)
		return t;
	c = mk_type(prog, t->kind);
	*c = *t;
	c->nullable = FALSE;
	return c;
}

Tlw0Type *
tlw0_type_with_null(
	Tlw0Program    *prog,
	Tlw0Type       *t
){
	Tlw0Type *c;

	if (t->nullable)
		return t;
	c = mk_type(prog, t->kind);
	*c = *t;
	c->nullable = TRUE;
	return c;
}

/* tname: an arena copy of the type's name for messages */
static const gchar *
tname(
	Tlw0Program    *prog,
	const Tlw0Type *t
){
	return tlw0_arena_take(prog->arena, tlw0_type_name(t));
}

/* ---------------------------------------------------------------------------
 * Checker context
 * ------------------------------------------------------------------------- */

typedef struct _Scope Scope;
struct _Scope
{
	GHashTable *names;   /* name -> Tlw0Symbol* */
	Scope      *parent;
};

typedef struct
{
	Tlw0Program *prog;
	Tlw0Module  *mod;
	Tlw0Item    *fn;
	Scope       *scope;
	gint         loop_depth;
	GHashTable  *cnames;     /* C local names used in the current function */
	GHashTable  *item_syms;  /* Tlw0Item* -> Tlw0Symbol* */
	GHashTable  *mod_syms;   /* Tlw0Module* -> Tlw0Symbol* */
	GPtrArray   *scopes;     /* every Scope created, for cleanup */
} Ctx;

static Tlw0Diag *
D(
	Ctx    *cx
){
	return cx->prog->diag;
}

static void
push_scope(
	Ctx    *cx
){
	Scope *s;

	s = g_new0(Scope, 1);
	s->names = g_hash_table_new(g_str_hash, g_str_equal);
	s->parent = cx->scope;
	cx->scope = s;
	g_ptr_array_add(cx->scopes, s);
}

static void
pop_scope(
	Ctx    *cx
){
	cx->scope = cx->scope->parent;
}

static void
free_scope(
	gpointer    p
){
	Scope *s;

	s = p;
	g_hash_table_unref(s->names);
	g_free(s);
}

/* a C name for a local unique within the function and clear of globals */
static gchar *
alloc_cname(
	Ctx            *cx,
	const gchar    *name
){
	g_autofree gchar *base = NULL;
	gchar *cand;
	gint n;

	if (tlw0_is_c_reserved(name))
		base = g_strdup_printf("%s_", name);
	else
		base = g_strdup(name);
	cand = g_strdup(base);
	n = 2;
	while (g_hash_table_contains(cx->cnames, cand) ||
	       g_hash_table_contains(cx->prog->c_globals, cand)) {
		g_free(cand);
		cand = g_strdup_printf("%s_%d", base, n++);
	}
	g_hash_table_add(cx->cnames, cand);
	return tlw0_arena_strdup(cx->prog->arena, cand);
}

static Tlw0Symbol *
declare_local(
	Ctx            *cx,
	const gchar    *name,
	Tlw0Type       *ty,
	gboolean        own,
	gboolean        mutable_,
	Tlw0SymKind     kind
){
	Tlw0Symbol *sym;

	sym = TLW0_NEW(cx->prog->arena, Tlw0Symbol);
	sym->kind = kind;
	sym->name = tlw0_arena_strdup(cx->prog->arena, name);
	sym->ty = ty;
	sym->own = own && tlw0_type_is_pointer(ty);
	sym->mutable_ = mutable_;
	sym->c_name = alloc_cname(cx, name);
	if (strcmp(name, "_") != 0)
		g_hash_table_insert(cx->scope->names, sym->name, sym);
	return sym;
}

static Tlw0Symbol *
item_symbol(
	Ctx        *cx,
	Tlw0Item   *it
){
	Tlw0Symbol *sym;

	sym = g_hash_table_lookup(cx->item_syms, it);
	if (sym != NULL)
		return sym;
	sym = TLW0_NEW(cx->prog->arena, Tlw0Symbol);
	sym->kind = TLW0_SYM_ITEM;
	sym->name = it->name;
	sym->item = it;
	sym->ty = it->ty;
	g_hash_table_insert(cx->item_syms, it, sym);
	return sym;
}

static Tlw0Symbol *
module_symbol(
	Ctx            *cx,
	Tlw0Module     *m
){
	Tlw0Symbol *sym;

	sym = g_hash_table_lookup(cx->mod_syms, m);
	if (sym != NULL)
		return sym;
	sym = TLW0_NEW(cx->prog->arena, Tlw0Symbol);
	sym->kind = TLW0_SYM_MODULE;
	sym->name = m->name;
	sym->module = m;
	g_hash_table_insert(cx->mod_syms, m, sym);
	return sym;
}

/* last component of a dotted module path: `tallowc.ast` -> `ast` */
static const gchar *
last_component(
	const gchar    *dotted
){
	const gchar *dot;

	dot = strrchr(dotted, '.');
	return dot != NULL ? dot + 1 : dotted;
}

/*
 * lookup_item:
 * An item visible unqualified in @m: its own items, then items of
 * unqualified imports (ambiguity is an error), then the prelude.
 */
static Tlw0Item *
lookup_item(
	Ctx            *cx,
	Tlw0Module     *m,
	const gchar    *name,
	const Tlw0Loc  *loc
){
	Tlw0Item *it;
	Tlw0Item *found;
	guint i;

	it = g_hash_table_lookup(m->names, name);
	if (it != NULL)
		return it;
	found = NULL;
	for (i = 0; i < m->imports->len; i++) {
		Tlw0Import *imp;
		Tlw0Item *cand;

		imp = g_ptr_array_index(m->imports, i);
		if (imp->module == NULL || imp->alias != NULL)
			continue;
		cand = g_hash_table_lookup(imp->module->names, name);
		if (cand == NULL)
			continue;
		if (found != NULL && found != cand && loc != NULL) {
			tlw0_diag_error(D(cx), loc, "E0305",
				"`%s` is ambiguous: defined in both `%s` and `%s`; qualify it",
				name, found->module->name, cand->module->name);
			return found;
		}
		found = cand;
	}
	if (found != NULL)
		return found;
	if (cx->prog->prelude != NULL && m != cx->prog->prelude)
		return g_hash_table_lookup(cx->prog->prelude->names, name);
	return NULL;
}

/* a module reachable by qualifier from @m: `ast` or an `as` alias */
static Tlw0Module *
lookup_module(
	Tlw0Module     *m,
	const gchar    *name
){
	guint i;

	for (i = 0; i < m->imports->len; i++) {
		Tlw0Import *imp;

		imp = g_ptr_array_index(m->imports, i);
		if (imp->module == NULL)
			continue;
		if (imp->alias != NULL ? strcmp(imp->alias, name) == 0
		                       : strcmp(last_component(imp->path), name) == 0)
			return imp->module;
	}
	return NULL;
}

/* resolve a possibly dotted name (`ast.Expr`) to an item */
static Tlw0Item *
lookup_path(
	Ctx            *cx,
	const gchar    *path,
	const Tlw0Loc  *loc
){
	const gchar *dot;

	dot = strrchr(path, '.');
	if (dot == NULL)
		return lookup_item(cx, cx->mod, path, loc);
	{
		g_autofree gchar *qual = g_strndup(path, (gsize)(dot - path));
		Tlw0Module *m;

		m = lookup_module(cx->mod, qual);
		if (m == NULL)
			m = g_hash_table_lookup(cx->prog->by_name, qual);
		if (m == NULL)
			return NULL;
		return g_hash_table_lookup(m->names, dot + 1);
	}
}

/* ---------------------------------------------------------------------------
 * Resolving syntactic types
 * ------------------------------------------------------------------------- */

static Tlw0Type *
resolve_type(
	Ctx            *cx,
	Tlw0TypeExpr   *te
){
	Tlw0Type *t;
	Tlw0Program *prog;

	prog = cx->prog;
	if (te == NULL)
		return prog->t_unit;
	t = NULL;
	switch (te->kind) {
	case TLW0_TE_UNIT:
		return prog->t_unit;
	case TLW0_TE_ARRAY:
		t = mk_type(prog, TLW0_T_ARRAY);
		t->elem = resolve_type(cx, te->elem);
		t->elem_own = te->elem->own != TLW0_OWN_BORROW;
		break;
	case TLW0_TE_MAP:
		t = mk_type(prog, TLW0_T_MAP);
		t->key = resolve_type(cx, te->key);
		t->elem = resolve_type(cx, te->elem);
		t->elem_own = te->elem->own != TLW0_OWN_BORROW;
		if (t->key->kind != TLW0_T_STR && t->key->kind != TLW0_T_I64 && t->key->kind != TLW0_T_ERROR) {
			tlw0_diag_error(D(cx), &te->key->loc, "E0401",
				"map keys must be `str` or `i64`, not `%s`", tname(prog, t->key));
		}
		break;
	case TLW0_TE_NAMED: {
		static const struct { const gchar *n; Tlw0TypeKind k; } prims[] = {
			{ "bool", TLW0_T_BOOL }, { "i8", TLW0_T_I8 }, { "i16", TLW0_T_I16 },
			{ "i32", TLW0_T_I32 }, { "i64", TLW0_T_I64 }, { "u8", TLW0_T_U8 },
			{ "u16", TLW0_T_U16 }, { "u32", TLW0_T_U32 }, { "u64", TLW0_T_U64 },
			{ "int", TLW0_T_INT }, { "f32", TLW0_T_F32 }, { "f64", TLW0_T_F64 },
			{ "str", TLW0_T_STR }, { "GError", TLW0_T_GERROR },
		};
		gsize i;
		Tlw0Item *it;

		for (i = 0; i < G_N_ELEMENTS(prims); i++) {
			if (strcmp(prims[i].n, te->name) == 0) {
				t = mk_type(prog, prims[i].k);
				break;
			}
		}
		if (t != NULL)
			break;
		it = lookup_path(cx, te->name, &te->loc);
		if (it == NULL || (it->kind != TLW0_I_STRUCT && it->kind != TLW0_I_SUM &&
		                   it->kind != TLW0_I_EXTERN_TYPE)) {
			tlw0_diag_error(D(cx), &te->loc, "E0302", "unknown type `%s`", te->name);
			return prog->t_error;
		}
		t = mk_type(prog, it->ty->kind);
		*t = *it->ty;
		break;
	}
	}
	if (te->nullable) {
		if (t->kind == TLW0_T_ENUM && g_ptr_array_find(prog->opt_enums, t->item, NULL) == FALSE)
			g_ptr_array_add(prog->opt_enums, t->item);
		t->nullable = TRUE;
	}
	return t;
}

/* ownership of a slot: explicit `own`/`borrow`, else @dflt */
static gboolean
slot_own(
	Tlw0TypeExpr   *te,
	Tlw0Type       *t,
	gboolean        dflt
){
	if (!tlw0_type_is_pointer(t))
		return FALSE;
	if (te == NULL)
		return dflt;
	if (te->own == TLW0_OWN_OWN)
		return TRUE;
	if (te->own == TLW0_OWN_BORROW)
		return FALSE;
	return dflt;
}

/* ---------------------------------------------------------------------------
 * Declarations: names, C names, signatures
 * ------------------------------------------------------------------------- */

static gchar *
take_global(
	Tlw0Program    *prog,
	const gchar    *want
){
	g_autofree gchar *base = NULL;
	gchar *cand;
	gint n;

	base = tlw0_is_c_reserved(want) && strcmp(want, "main") != 0 && !g_str_has_prefix(want, "tlw_user_") ? g_strdup_printf("%s_", want)
	                                                              : g_strdup(want);
	cand = g_strdup(base);
	n = 2;
	while (g_hash_table_contains(prog->c_globals, cand)) {
		g_free(cand);
		cand = g_strdup_printf("%s_%d", base, n++);
	}
	g_hash_table_add(prog->c_globals, cand);
	return tlw0_arena_strdup(prog->arena, cand);
}

static void
name_module(
	Tlw0Program    *prog,
	Tlw0Module     *m
){
	if (m->c_prefix == NULL) {
		if (m->name == NULL)
			m->c_prefix = tlw0_arena_strdup(prog->arena, "");
		else
			m->c_prefix = tlw0_arena_take(prog->arena, tlw0_snake_case(m->name));
	}
	m->c_type_prefix = tlw0_arena_take(prog->arena, tlw0_pascal_case(m->c_prefix));
}

static gchar *
prefixed(
	Tlw0Program    *prog,
	Tlw0Module     *m,
	const gchar    *name
){
	if (m->c_prefix[0] == '\0')
		return tlw0_arena_strdup(prog->arena, name);
	return tlw0_arena_take(prog->arena, g_strdup_printf("%s_%s", m->c_prefix, name));
}

/* claim a generated helper name (`foo_new`, `foo_free`, ...) at file scope */
static void
reserve_helper(
	Tlw0Program    *prog,
	const gchar    *snake,
	const gchar    *suffix
){
	g_hash_table_add(prog->c_globals, g_strdup_printf("%s%s", snake, suffix));
}

/* first pass: per-module name tables, nominal types and C names */
static void
declare_items(
	Ctx        *cx,
	Tlw0Module *m
){
	Tlw0Program *prog;
	guint i;

	prog = cx->prog;
	m->names = g_hash_table_new(g_str_hash, g_str_equal);
	for (i = 0; i < m->items->len; i++) {
		Tlw0Item *it;
		Tlw0Item *prev;

		it = g_ptr_array_index(m->items, i);
		if (it->kind == TLW0_I_INCLUDE || it->name == NULL)
			continue;
		prev = g_hash_table_lookup(m->names, it->name);
		if (prev != NULL) {
			tlw0_diag_error(prog->diag, &it->loc, "E0304", "`%s` is already defined", it->name);
			tlw0_diag_note(prog->diag, &prev->loc, "first defined here");
			continue;
		}
		g_hash_table_insert(m->names, it->name, it);

		switch (it->kind) {
		case TLW0_I_STRUCT: {
			g_autofree gchar *snake = tlw0_snake_case(it->name);

			it->ty = mk_type(prog, TLW0_T_STRUCT);
			it->ty->item = it;
			it->c_name = take_global(prog, tlw0_arena_take(prog->arena,
				g_strdup_printf("%s%s", m->c_type_prefix, it->name)));
			it->c_snake = prefixed(prog, m, snake);
			reserve_helper(prog, it->c_snake, "_new");
			reserve_helper(prog, it->c_snake, "_free");
			break;
		}
		case TLW0_I_SUM: {
			g_autofree gchar *snake = tlw0_snake_case(it->name);

			it->ty = mk_type(prog, it->is_enum ? TLW0_T_ENUM : TLW0_T_SUM);
			it->ty->item = it;
			it->c_name = take_global(prog, tlw0_arena_take(prog->arena,
				g_strdup_printf("%s%s", m->c_type_prefix, it->name)));
			it->c_snake = prefixed(prog, m, snake);
			it->c_upper = tlw0_arena_take(prog->arena, g_ascii_strup(it->c_snake, -1));
			reserve_helper(prog, it->c_snake, "_free");
			reserve_helper(prog, it->c_snake, "_opt_some");
			reserve_helper(prog, it->c_snake, "_opt_none");
			{
				guint v;

				for (v = 0; v < it->variants->len; v++) {
					g_autofree gchar *vs = tlw0_snake_case(((Tlw0Variant *)g_ptr_array_index(it->variants, v))->name);
					g_autofree gchar *suffix = g_strdup_printf("_new_%s", vs);

					reserve_helper(prog, it->c_snake, suffix);
				}
			}
			break;
		}
		case TLW0_I_EXTERN_TYPE:
			it->ty = mk_type(prog, TLW0_T_EXTERN);
			it->ty->item = it;
			it->c_name = it->cname;
			break;
		case TLW0_I_EXTERN_FN:
			it->c_name = it->cname;
			g_hash_table_add(prog->c_globals, g_strdup(it->cname));
			break;
		case TLW0_I_FN:
			/* named in the second pass, after generated helpers are reserved */
			break;
		default:
			break;
		}
	}

	/* second pass: functions and constants, so a user function such as
	 * `loc_new` cannot take the name of struct Loc's generated constructor */
	for (i = 0; i < m->items->len; i++) {
		Tlw0Item *it;

		it = g_ptr_array_index(m->items, i);
		if (it->name == NULL || g_hash_table_lookup(m->names, it->name) != it)
			continue;
		switch (it->kind) {
		case TLW0_I_FN:
			if (m == prog->root && strcmp(it->name, "main") == 0) {
				it->c_name = take_global(prog, "tlw_user_main");
				prog->main_fn = it;
			} else {
				it->c_name = take_global(prog, prefixed(prog, m, it->name));
			}
			break;
		case TLW0_I_CONST: {
			g_autofree gchar *up = g_ascii_strup(it->name, -1);

			it->c_name = take_global(prog, prefixed(prog, m, up));
			break;
		}
		default:
			break;
		}
	}
}

/* second pass: field/param/return types (needs every nominal type) */
static void
declare_signatures(
	Ctx        *cx,
	Tlw0Module *m
){
	guint i;
	guint j;

	cx->mod = m;
	for (i = 0; i < m->items->len; i++) {
		Tlw0Item *it;

		it = g_ptr_array_index(m->items, i);
		switch (it->kind) {
		case TLW0_I_STRUCT:
			for (j = 0; j < it->fields->len; j++) {
				Tlw0Field *f;
				guint k;

				f = g_ptr_array_index(it->fields, j);
				f->ty = resolve_type(cx, f->type_expr);
				f->own = slot_own(f->type_expr, f->ty, TRUE);
				if (f->ty->kind == TLW0_T_UNIT)
					tlw0_diag_error(D(cx), &f->loc, "E0401", "a field cannot have type `()`");
				for (k = 0; k < j; k++)
					if (strcmp(((Tlw0Field *)g_ptr_array_index(it->fields, k))->name, f->name) == 0)
						tlw0_diag_error(D(cx), &f->loc, "E0418", "duplicate field `%s`", f->name);
			}
			break;
		case TLW0_I_SUM:
			for (j = 0; j < it->variants->len; j++) {
				Tlw0Variant *v;
				guint k;

				v = g_ptr_array_index(it->variants, j);
				for (k = 0; k < j; k++)
					if (strcmp(((Tlw0Variant *)g_ptr_array_index(it->variants, k))->name, v->name) == 0)
						tlw0_diag_error(D(cx), &v->loc, "E0304", "duplicate variant `%s`", v->name);
				for (k = 0; k < v->fields->len; k++) {
					Tlw0Field *f;

					f = g_ptr_array_index(v->fields, k);
					f->ty = resolve_type(cx, f->type_expr);
					f->own = slot_own(f->type_expr, f->ty, TRUE);
				}
			}
			break;
		case TLW0_I_FN:
		case TLW0_I_EXTERN_FN:
			for (j = 0; j < it->params->len; j++) {
				Tlw0Param *prm;

				prm = g_ptr_array_index(it->params, j);
				prm->ty = resolve_type(cx, prm->type_expr);
				prm->own = slot_own(prm->type_expr, prm->ty, FALSE);
				if (prm->ty->kind == TLW0_T_UNIT)
					tlw0_diag_error(D(cx), &prm->loc, "E0401", "a parameter cannot have type `()`");
			}
			it->ret_ty = resolve_type(cx, it->ret);
			it->ret_own = slot_own(it->ret, it->ret_ty, FALSE);
			break;
		case TLW0_I_CONST:
			break;
		default:
			break;
		}
	}
}

/* ---------------------------------------------------------------------------
 * Expressions
 * ------------------------------------------------------------------------- */

static void check_expr(Ctx *cx, Tlw0Expr *e, Tlw0Type *expect, gboolean want_value);
static void check_block(Ctx *cx, Tlw0Block *b);
static gboolean stmt_diverges(Tlw0Stmt *s);
static gboolean block_diverges(Tlw0Block *b);

static void
set(
	Tlw0Expr   *e,
	Tlw0Type   *ty,
	Tlw0Mode    mode
){
	e->ty = ty;
	e->mode = tlw0_type_is_pointer(ty) || ty->kind == TLW0_T_ERROR ? mode : TLW0_MODE_VALUE;
	if (ty->nullable && !tlw0_type_is_pointer(ty))
		e->mode = TLW0_MODE_VALUE;
}

static gboolean
is_error(
	const Tlw0Type *t
){
	return t == NULL || t->kind == TLW0_T_ERROR;
}

/*
 * assignable:
 * Can a value of type @from go where @to is expected? Equal types, a
 * non-null value into a nullable slot, or `never`.
 */
static gboolean
assignable(
	Ctx            *cx,
	Tlw0Type       *from,
	Tlw0Type       *to
){
	if (is_error(from) || is_error(to) || from->kind == TLW0_T_NEVER)
		return TRUE;
	if (tlw0_type_equal(from, to))
		return TRUE;
	if (to->nullable && !from->nullable)
		return tlw0_type_equal(tlw0_type_strip_null(cx->prog, to), from);
	return FALSE;
}

/*
 * coerce:
 * Check @e against a slot of type @ty that owns (@own) or borrows its
 * value. Reports type mismatches and ownership violations.
 */
static void
coerce(
	Ctx            *cx,
	Tlw0Expr       *e,
	Tlw0Type       *ty,
	gboolean        own,
	const gchar    *what
){
	check_expr(cx, e, ty, TRUE);
	if (e->ty->kind == TLW0_T_UNIT && ty->kind != TLW0_T_UNIT) {
		tlw0_diag_error(D(cx), &e->loc, "E0419", "%s has no value (type `()`)", what);
		return;
	}
	if (!assignable(cx, e->ty, ty)) {
		if (e->ty->nullable && !ty->nullable &&
		    tlw0_type_equal(tlw0_type_strip_null(cx->prog, e->ty), ty)) {
			tlw0_diag_error(D(cx), &e->loc, "E0408",
				"%s may be `none` (type `%s`); handle it with `??`, `match` or `.unwrap()`",
				what, tname(cx->prog, e->ty));
			return;
		}
		tlw0_diag_error(D(cx), &e->loc, "E0401", "%s: expected `%s`, found `%s`",
			what, tname(cx->prog, ty), tname(cx->prog, e->ty));
		return;
	}
	if (!tlw0_type_is_pointer(ty) || e->ty->kind == TLW0_T_NEVER)
		return;
	if (own && e->mode == TLW0_MODE_BORROWED) {
		tlw0_diag_error(D(cx), &e->loc, "E0601",
			"%s needs an owned `%s` but this value is borrowed; copy it with `.dup()`",
			what, tname(cx->prog, ty));
	}
}

static gboolean
is_upper(
	const gchar    *s
){
	return s != NULL && g_ascii_isupper(s[0]);
}

/*
 * find_variant:
 * Resolve a variant name, optionally `Type.Variant`. With @hint (the
 * expected sum type) an unqualified name is looked up there first.
 */
static gboolean
find_variant(
	Ctx            *cx,
	const gchar    *name,
	Tlw0Type       *hint,
	const Tlw0Loc  *loc,
	Tlw0Item      **out_item,
	gint           *out_idx
){
	const gchar *dot;
	GPtrArray *mods;
	Tlw0Item *found;
	gint found_idx;
	guint i;

	*out_item = NULL;
	*out_idx = -1;
	dot = strrchr(name, '.');
	if (dot != NULL) {
		g_autofree gchar *tpath = g_strndup(name, (gsize)(dot - name));
		Tlw0Item *it;

		it = lookup_path(cx, tpath, loc);
		if (it == NULL || it->kind != TLW0_I_SUM)
			return FALSE;
		for (i = 0; i < it->variants->len; i++) {
			if (strcmp(((Tlw0Variant *)g_ptr_array_index(it->variants, i))->name, dot + 1) == 0) {
				*out_item = it;
				*out_idx = (gint)i;
				return TRUE;
			}
		}
		return FALSE;
	}
	if (hint != NULL && (hint->kind == TLW0_T_SUM || hint->kind == TLW0_T_ENUM)) {
		for (i = 0; i < hint->item->variants->len; i++) {
			if (strcmp(((Tlw0Variant *)g_ptr_array_index(hint->item->variants, i))->name, name) == 0) {
				*out_item = hint->item;
				*out_idx = (gint)i;
				return TRUE;
			}
		}
	}
	/* search the current module, unqualified imports, the prelude */
	mods = g_ptr_array_new();
	g_ptr_array_add(mods, cx->mod);
	for (i = 0; i < cx->mod->imports->len; i++) {
		Tlw0Import *imp;

		imp = g_ptr_array_index(cx->mod->imports, i);
		if (imp->module != NULL && imp->alias == NULL)
			g_ptr_array_add(mods, imp->module);
	}
	if (cx->prog->prelude != NULL)
		g_ptr_array_add(mods, cx->prog->prelude);
	found = NULL;
	found_idx = -1;
	for (i = 0; i < mods->len; i++) {
		Tlw0Module *m;
		guint j;

		m = g_ptr_array_index(mods, i);
		for (j = 0; j < m->items->len; j++) {
			Tlw0Item *it;
			guint k;

			it = g_ptr_array_index(m->items, j);
			if (it->kind != TLW0_I_SUM)
				continue;
			for (k = 0; k < it->variants->len; k++) {
				if (strcmp(((Tlw0Variant *)g_ptr_array_index(it->variants, k))->name, name) != 0)
					continue;
				if (found != NULL && found != it) {
					tlw0_diag_error(D(cx), loc, "E0305",
						"variant `%s` exists in both `%s` and `%s`; write `%s.%s`",
						name, found->name, it->name, it->name, name);
					g_ptr_array_unref(mods);
					*out_item = found;
					*out_idx = found_idx;
					return TRUE;
				}
				found = it;
				found_idx = (gint)k;
			}
		}
	}
	g_ptr_array_unref(mods);
	*out_item = found;
	*out_idx = found_idx;
	return found != NULL;
}

static Tlw0Variant *
variant_at(
	Tlw0Item   *sum,
	gint        idx
){
	return g_ptr_array_index(sum->variants, (guint)idx);
}

static Tlw0Field *
find_field(
	GPtrArray      *fields,
	const gchar    *name
){
	guint i;

	for (i = 0; i < fields->len; i++) {
		Tlw0Field *f;

		f = g_ptr_array_index(fields, i);
		if (strcmp(f->name, name) == 0)
			return f;
	}
	return NULL;
}

/* constructor: struct literal, variant with fields, or bare variant */
static void
check_construct(
	Ctx        *cx,
	Tlw0Expr   *e,
	Tlw0Type   *hint
){
	Tlw0Item *it;
	GPtrArray *fields;
	guint i;

	fields = NULL;
	it = NULL;
	if (strchr(e->name, '.') == NULL || is_upper(last_component(e->name))) {
		Tlw0Item *direct;

		direct = lookup_path(cx, e->name, NULL);
		if (direct != NULL && direct->kind == TLW0_I_STRUCT) {
			it = direct;
			fields = it->fields;
			e->variant_of = NULL;
			set(e, it->ty, TLW0_MODE_OWNED);
		}
	}
	if (it == NULL) {
		Tlw0Item *sum;
		gint idx;

		if (!find_variant(cx, e->name, hint != NULL ? tlw0_type_strip_null(cx->prog, hint) : NULL,
		                  &e->loc, &sum, &idx)) {
			tlw0_diag_error(D(cx), &e->loc, "E0306", "no struct or variant named `%s`", e->name);
			set(e, cx->prog->t_error, TLW0_MODE_OWNED);
			return;
		}
		it = sum;
		e->variant_of = sum;
		e->variant_idx = idx;
		fields = variant_at(sum, idx)->fields;
		set(e, sum->ty, TLW0_MODE_OWNED);
	}
	if (e->fields == NULL)
		e->fields = tlw0_arena_ptr_array(cx->prog->arena);
	/* every given field exists once */
	for (i = 0; i < e->fields->len; i++) {
		Tlw0FieldInit *fi;
		Tlw0Field *f;
		guint k;

		fi = g_ptr_array_index(e->fields, i);
		f = find_field(fields, fi->name);
		for (k = 0; k < i; k++)
			if (strcmp(((Tlw0FieldInit *)g_ptr_array_index(e->fields, k))->name, fi->name) == 0)
				tlw0_diag_error(D(cx), &fi->loc, "E0418", "field `%s` given twice", fi->name);
		if (f == NULL) {
			tlw0_diag_error(D(cx), &fi->loc, "E0307", "`%s` has no field `%s`",
				e->variant_of != NULL ? variant_at(e->variant_of, e->variant_idx)->name : it->name,
				fi->name);
			check_expr(cx, fi->value, NULL, TRUE);
			continue;
		}
		coerce(cx, fi->value, f->ty, f->own,
			tlw0_arena_take(cx->prog->arena, g_strdup_printf("field `%s`", f->name)));
	}
	/* every non-nullable field is given */
	for (i = 0; i < fields->len; i++) {
		Tlw0Field *f;
		gboolean given;
		guint k;

		f = g_ptr_array_index(fields, i);
		given = FALSE;
		for (k = 0; k < e->fields->len; k++)
			if (strcmp(((Tlw0FieldInit *)g_ptr_array_index(e->fields, k))->name, f->name) == 0)
				given = TRUE;
		if (!given && !f->ty->nullable)
			tlw0_diag_error(D(cx), &e->loc, "E0409", "missing field `%s`", f->name);
	}
}

/* interpolation is defined for these types */
static gboolean
interpolable(
	const Tlw0Type *t
){
	if (t->nullable)
		return FALSE;
	return t->kind == TLW0_T_STR || tlw0_type_is_int(t) || tlw0_type_is_float(t) ||
	       t->kind == TLW0_T_BOOL || t->kind == TLW0_T_ERROR;
}

static void
check_string(
	Ctx        *cx,
	Tlw0Expr   *e
){
	guint i;
	gboolean interp;

	interp = FALSE;
	for (i = 0; i < e->parts->len; i++) {
		Tlw0StrPart *part;

		part = g_ptr_array_index(e->parts, i);
		if (part->expr == NULL)
			continue;
		interp = TRUE;
		check_expr(cx, part->expr, NULL, TRUE);
		if (!interpolable(part->expr->ty))
			tlw0_diag_error(D(cx), &part->expr->loc, "E0410",
				"cannot interpolate a value of type `%s`%s", tname(cx->prog, part->expr->ty),
				part->expr->ty->nullable ? "; handle `none` first (`?? \"...\"`)" : "");
		if (part->spec != NULL && part->expr->ty->kind == TLW0_T_BOOL)
			tlw0_diag_error(D(cx), &part->loc, "E0208", "a bool takes no format specification");
	}
	set(e, cx->prog->t_str, interp ? TLW0_MODE_OWNED : TLW0_MODE_LITERAL);
}

static gboolean
type_has_method_prefix(
	Tlw0Type       *t,
	gchar         **out_prefix,
	Tlw0Module    **out_mod
){
	*out_mod = NULL;
	switch (t->kind) {
	case TLW0_T_STR:
		*out_prefix = g_strdup("str");
		return TRUE;
	case TLW0_T_STRUCT:
	case TLW0_T_SUM:
	case TLW0_T_ENUM:
	case TLW0_T_EXTERN:
		*out_prefix = tlw0_snake_case(t->item->name);
		*out_mod = t->item->module;
		return TRUE;
	default:
		if (tlw0_type_is_int(t) || tlw0_type_is_float(t) || t->kind == TLW0_T_BOOL) {
			g_autofree gchar *n = tlw0_type_name(t);

			*out_prefix = g_strdup(n);
			return TRUE;
		}
		return FALSE;
	}
}

/* check call arguments against a function's parameters (offset skips the receiver) */
static void
check_args(
	Ctx        *cx,
	Tlw0Expr   *call,
	Tlw0Item   *fn,
	Tlw0Expr   *receiver
){
	guint nargs;
	guint i;
	guint off;

	off = receiver != NULL ? 1 : 0;
	nargs = call->args->len + off;
	if (nargs != fn->params->len) {
		tlw0_diag_error(D(cx), &call->loc, "E0402", "`%s` takes %u argument%s, %u given",
			fn->name, fn->params->len - off, fn->params->len - off == 1 ? "" : "s",
			call->args->len);
	}
	if (receiver != NULL && fn->params->len > 0) {
		Tlw0Param *prm;

		prm = g_ptr_array_index(fn->params, 0);
		coerce(cx, receiver, prm->ty, prm->own, "the receiver");
	}
	for (i = 0; i < call->args->len; i++) {
		Tlw0Expr *a;

		a = g_ptr_array_index(call->args, i);
		if (i + off < fn->params->len) {
			Tlw0Param *prm;

			prm = g_ptr_array_index(fn->params, i + off);
			coerce(cx, a, prm->ty, prm->own,
				tlw0_arena_take(cx->prog->arena, g_strdup_printf("argument `%s` of `%s`", prm->name, fn->name)));
		} else {
			check_expr(cx, a, NULL, TRUE);
		}
	}
}

static void
finish_call(
	Ctx        *cx,
	Tlw0Expr   *e,
	Tlw0Item   *fn
){
	e->callee_item = fn;
	e->fallible_call = fn->fallible;
	set(e, fn->ret_ty, fn->ret_own ? TLW0_MODE_OWNED : TLW0_MODE_BORROWED);
	if (fn->fallible && !e->try_target)
		tlw0_diag_error(D(cx), &e->loc, "E0416",
			"`%s` can fail: propagate with `?` or handle it with `match ... { ok v => ..., err e => ... }`",
			fn->name);
}

static void
expect_args(
	Ctx        *cx,
	Tlw0Expr   *e,
	guint       n,
	const gchar *name
){
	guint i;

	if (e->args->len != n)
		tlw0_diag_error(D(cx), &e->loc, "E0402", "`%s` takes %u argument%s, %u given",
			name, n, n == 1 ? "" : "s", e->args->len);
	(void)i;
}

/* builtin methods on arrays, maps and optionals */
static gboolean
check_builtin_method(
	Ctx        *cx,
	Tlw0Expr   *e,
	Tlw0Expr   *recv,
	const gchar *m
){
	Tlw0Type *t;
	Tlw0Program *prog;

	prog = cx->prog;
	t = recv->ty;
	if (strcmp(m, "dup") == 0 && t->kind == TLW0_T_STR && !t->nullable) {
		expect_args(cx, e, 0, "dup");
		e->builtin = TLW0_B_DUP;
		set(e, prog->t_str, TLW0_MODE_OWNED);
		return TRUE;
	}
	if (t->nullable && (strcmp(m, "unwrap") == 0 || strcmp(m, "is_some") == 0 || strcmp(m, "is_none") == 0)) {
		expect_args(cx, e, 0, m);
		if (strcmp(m, "unwrap") == 0) {
			e->builtin = TLW0_B_OPT_UNWRAP;
			set(e, tlw0_type_strip_null(prog, t), recv->mode == TLW0_MODE_OWNED ? TLW0_MODE_OWNED
			                                                                   : TLW0_MODE_BORROWED);
			if (recv->mode == TLW0_MODE_LOCAL_OWN)
				e->mode = TLW0_MODE_BORROWED;
		} else {
			e->builtin = strcmp(m, "is_some") == 0 ? TLW0_B_OPT_IS_SOME : TLW0_B_OPT_IS_NONE;
			set(e, prog->t_bool, TLW0_MODE_VALUE);
		}
		return TRUE;
	}
	if (t->nullable)
		return FALSE;
	if (t->kind == TLW0_T_ARRAY) {
		if (strcmp(m, "len") == 0) {
			expect_args(cx, e, 0, m);
			e->builtin = TLW0_B_ARRAY_LEN;
			set(e, prog->t_i64, TLW0_MODE_VALUE);
		} else if (strcmp(m, "is_empty") == 0) {
			expect_args(cx, e, 0, m);
			e->builtin = TLW0_B_ARRAY_IS_EMPTY;
			set(e, prog->t_bool, TLW0_MODE_VALUE);
		} else if (strcmp(m, "push") == 0) {
			expect_args(cx, e, 1, m);
			e->builtin = TLW0_B_ARRAY_PUSH;
			if (e->args->len == 1)
				coerce(cx, g_ptr_array_index(e->args, 0), t->elem, t->elem_own, "the pushed element");
			set(e, prog->t_unit, TLW0_MODE_VALUE);
		} else if (strcmp(m, "pop") == 0) {
			expect_args(cx, e, 0, m);
			e->builtin = TLW0_B_ARRAY_POP;
			set(e, t->elem, t->elem_own ? TLW0_MODE_OWNED : TLW0_MODE_BORROWED);
		} else if (strcmp(m, "last") == 0) {
			expect_args(cx, e, 0, m);
			e->builtin = TLW0_B_ARRAY_LAST;
			set(e, t->elem, TLW0_MODE_BORROWED);
		} else if (strcmp(m, "insert") == 0) {
			expect_args(cx, e, 2, m);
			e->builtin = TLW0_B_ARRAY_INSERT;
			if (e->args->len == 2) {
				coerce(cx, g_ptr_array_index(e->args, 0), prog->t_i64, FALSE, "the index");
				coerce(cx, g_ptr_array_index(e->args, 1), t->elem, t->elem_own, "the inserted element");
			}
			if (!tlw0_type_is_pointer(t->elem))
				tlw0_diag_error(D(cx), &e->loc, "E0405", "`insert` needs an array of pointers");
			set(e, prog->t_unit, TLW0_MODE_VALUE);
		} else if (strcmp(m, "remove") == 0) {
			expect_args(cx, e, 1, m);
			e->builtin = TLW0_B_ARRAY_REMOVE;
			if (e->args->len == 1)
				coerce(cx, g_ptr_array_index(e->args, 0), prog->t_i64, FALSE, "the index");
			set(e, prog->t_unit, TLW0_MODE_VALUE);
		} else if (strcmp(m, "clear") == 0) {
			expect_args(cx, e, 0, m);
			e->builtin = TLW0_B_ARRAY_CLEAR;
			set(e, prog->t_unit, TLW0_MODE_VALUE);
		} else if (strcmp(m, "sort") == 0 && t->elem->kind == TLW0_T_STR) {
			expect_args(cx, e, 0, m);
			e->builtin = TLW0_B_ARRAY_SORT;
			set(e, prog->t_unit, TLW0_MODE_VALUE);
		} else if (strcmp(m, "join") == 0 && t->elem->kind == TLW0_T_STR) {
			expect_args(cx, e, 1, m);
			e->builtin = TLW0_B_ARRAY_JOIN;
			if (e->args->len == 1)
				coerce(cx, g_ptr_array_index(e->args, 0), prog->t_str, FALSE, "the separator");
			set(e, prog->t_str, TLW0_MODE_OWNED);
		} else {
			return FALSE;
		}
		return TRUE;
	}
	if (t->kind == TLW0_T_MAP) {
		if (strcmp(m, "len") == 0) {
			expect_args(cx, e, 0, m);
			e->builtin = TLW0_B_MAP_LEN;
			set(e, prog->t_i64, TLW0_MODE_VALUE);
		} else if (strcmp(m, "has") == 0 || strcmp(m, "remove") == 0) {
			expect_args(cx, e, 1, m);
			e->builtin = strcmp(m, "has") == 0 ? TLW0_B_MAP_HAS : TLW0_B_MAP_REMOVE;
			if (e->args->len == 1)
				coerce(cx, g_ptr_array_index(e->args, 0), t->key, FALSE, "the key");
			set(e, e->builtin == TLW0_B_MAP_HAS ? prog->t_bool : prog->t_unit, TLW0_MODE_VALUE);
		} else if (strcmp(m, "keys") == 0) {
			Tlw0Type *kt;

			expect_args(cx, e, 0, m);
			e->builtin = TLW0_B_MAP_KEYS;
			kt = mk_type(prog, TLW0_T_ARRAY);
			kt->elem = t->key;
			kt->elem_own = FALSE;
			set(e, kt, TLW0_MODE_OWNED);
		} else {
			return FALSE;
		}
		return TRUE;
	}
	return FALSE;
}

/* find `prefix_method` for a method call */
static Tlw0Item *
find_method(
	Ctx            *cx,
	Tlw0Type       *t,
	const gchar    *m
){
	g_autofree gchar *prefix = NULL;
	g_autofree gchar *fname = NULL;
	Tlw0Module *tmod;
	Tlw0Item *it;

	if (!type_has_method_prefix(t, &prefix, &tmod))
		return NULL;
	fname = g_strdup_printf("%s_%s", prefix, m);
	it = NULL;
	if (tmod != NULL)
		it = g_hash_table_lookup(tmod->names, fname);
	if (it == NULL)
		it = lookup_item(cx, cx->mod, fname, NULL);
	if (it != NULL && it->kind != TLW0_I_FN && it->kind != TLW0_I_EXTERN_FN)
		return NULL;
	return it;
}

static void
check_call(
	Ctx        *cx,
	Tlw0Expr   *e
){
	Tlw0Expr *callee;
	Tlw0Program *prog;

	prog = cx->prog;
	callee = e->a;

	/* plain name: a function, an extern or a builtin */
	if (callee->kind == TLW0_E_IDENT) {
		Tlw0Symbol *local;
		Scope *s;
		Tlw0Item *it;
		const gchar *n;

		n = callee->name;
		local = NULL;
		for (s = cx->scope; s != NULL && local == NULL; s = s->parent)
			local = g_hash_table_lookup(s->names, n);
		if (local != NULL) {
			tlw0_diag_error(D(cx), &callee->loc, "E0403", "`%s` is a local variable, not a function", n);
			set(e, prog->t_error, TLW0_MODE_VALUE);
			return;
		}
		it = lookup_item(cx, cx->mod, n, &callee->loc);
		if (it != NULL && (it->kind == TLW0_I_FN || it->kind == TLW0_I_EXTERN_FN)) {
			check_args(cx, e, it, NULL);
			finish_call(cx, e, it);
			return;
		}
		if (strcmp(n, "panic") == 0 || strcmp(n, "exit") == 0 || strcmp(n, "assert") == 0 ||
		    strcmp(n, "fail") == 0) {
			if (strcmp(n, "panic") == 0) {
				e->builtin = TLW0_B_PANIC;
				expect_args(cx, e, 1, n);
				if (e->args->len == 1)
					coerce(cx, g_ptr_array_index(e->args, 0), prog->t_str, FALSE, "the panic message");
				set(e, prog->t_never, TLW0_MODE_VALUE);
			} else if (strcmp(n, "exit") == 0) {
				e->builtin = TLW0_B_EXIT;
				expect_args(cx, e, 1, n);
				if (e->args->len == 1)
					coerce(cx, g_ptr_array_index(e->args, 0), prog->t_i64, FALSE, "the exit status");
				set(e, prog->t_never, TLW0_MODE_VALUE);
			} else if (strcmp(n, "assert") == 0) {
				e->builtin = TLW0_B_ASSERT;
				expect_args(cx, e, 1, n);
				if (e->args->len == 1)
					coerce(cx, g_ptr_array_index(e->args, 0), prog->t_bool, FALSE, "the assertion");
				set(e, prog->t_unit, TLW0_MODE_VALUE);
			} else {
				Tlw0Expr *a;

				e->builtin = TLW0_B_FAIL;
				expect_args(cx, e, 1, n);
				if (cx->fn == NULL || !cx->fn->fallible)
					tlw0_diag_error(D(cx), &e->loc, "E0415",
						"`fail` is only allowed in a function declared `! GError`");
				if (e->args->len == 1) {
					a = g_ptr_array_index(e->args, 0);
					check_expr(cx, a, prog->t_str, TRUE);
					if (a->ty->kind == TLW0_T_GERROR) {
						if (a->mode != TLW0_MODE_LOCAL_OWN && a->mode != TLW0_MODE_OWNED)
							tlw0_diag_error(D(cx), &a->loc, "E0601",
								"`fail(e)` passes the error on: it needs an owned `GError`");
					} else if (a->ty->kind != TLW0_T_STR && !is_error(a->ty)) {
						tlw0_diag_error(D(cx), &a->loc, "E0401",
							"`fail` takes a message `str` or a `GError`, found `%s`", tname(prog, a->ty));
					}
				}
				set(e, prog->t_never, TLW0_MODE_VALUE);
			}
			return;
		}
		if (it != NULL)
			tlw0_diag_error(D(cx), &callee->loc, "E0403", "`%s` is not a function", n);
		else
			tlw0_diag_error(D(cx), &callee->loc, "E0301", "unknown function `%s`", n);
		set(e, prog->t_error, TLW0_MODE_VALUE);
		{
			guint i;

			for (i = 0; i < e->args->len; i++)
				check_expr(cx, g_ptr_array_index(e->args, i), NULL, TRUE);
		}
		return;
	}

	/* a.m(...): module-qualified function or method call */
	if (callee->kind == TLW0_E_FIELD) {
		Tlw0Expr *recv;
		Tlw0Item *it;

		recv = callee->a;
		if (recv->kind == TLW0_E_IDENT) {
			Tlw0Symbol *local;
			Scope *s;
			Tlw0Module *m;

			local = NULL;
			for (s = cx->scope; s != NULL && local == NULL; s = s->parent)
				local = g_hash_table_lookup(s->names, recv->name);
			m = local == NULL ? lookup_module(cx->mod, recv->name) : NULL;
			if (m != NULL) {
				it = g_hash_table_lookup(m->names, callee->name);
				if (it == NULL || (it->kind != TLW0_I_FN && it->kind != TLW0_I_EXTERN_FN)) {
					tlw0_diag_error(D(cx), &callee->loc, "E0301", "module `%s` has no function `%s`",
						recv->name, callee->name);
					set(e, prog->t_error, TLW0_MODE_VALUE);
					return;
				}
				check_args(cx, e, it, NULL);
				finish_call(cx, e, it);
				return;
			}
		}
		check_expr(cx, recv, NULL, TRUE);
		if (is_error(recv->ty)) {
			set(e, prog->t_error, TLW0_MODE_VALUE);
			return;
		}
		e->is_method = TRUE;
		if (check_builtin_method(cx, e, recv, callee->name))
			return;
		it = find_method(cx, tlw0_type_strip_null(prog, recv->ty), callee->name);
		if (it == NULL || recv->ty->nullable) {
			if (recv->ty->nullable && it != NULL)
				tlw0_diag_error(D(cx), &recv->loc, "E0408",
					"method `%s` called on a value that may be `none` (type `%s`)",
					callee->name, tname(prog, recv->ty));
			else
				tlw0_diag_error(D(cx), &callee->loc, "E0308", "type `%s` has no method `%s`",
					tname(prog, recv->ty), callee->name);
			set(e, prog->t_error, TLW0_MODE_VALUE);
			return;
		}
		/* the receiver was checked once already; coerce re-checks it */
		check_args(cx, e, it, recv);
		finish_call(cx, e, it);
		return;
	}
	tlw0_diag_error(D(cx), &e->loc, "E0403", "this expression cannot be called");
	set(e, prog->t_error, TLW0_MODE_VALUE);
}

/* result mode when two branch values merge (match arms, ??) */
static Tlw0Mode
merge_mode(
	Tlw0Mode    a,
	Tlw0Mode    b
){
	if (a == TLW0_MODE_VALUE)
		return b;
	if (b == TLW0_MODE_VALUE)
		return a;
	if ((a == TLW0_MODE_BORROWED || a == TLW0_MODE_LITERAL) &&
	    (b == TLW0_MODE_BORROWED || b == TLW0_MODE_LITERAL))
		return a == b ? a : TLW0_MODE_BORROWED;
	return TLW0_MODE_OWNED;
}

static void check_match(Ctx *cx, Tlw0Expr *e, Tlw0Type *expect, gboolean want_value);

static void
check_ident(
	Ctx        *cx,
	Tlw0Expr   *e,
	Tlw0Type   *expect
){
	Tlw0Symbol *sym;
	Scope *s;
	Tlw0Item *it;

	sym = NULL;
	for (s = cx->scope; s != NULL && sym == NULL; s = s->parent)
		sym = g_hash_table_lookup(s->names, e->name);
	if (sym != NULL) {
		sym->used = TRUE;
		e->sym = sym;
		set(e, sym->ty, sym->own ? TLW0_MODE_LOCAL_OWN : TLW0_MODE_BORROWED);
		return;
	}
	it = lookup_item(cx, cx->mod, e->name, &e->loc);
	if (it != NULL && it->kind == TLW0_I_CONST) {
		e->sym = item_symbol(cx, it);
		if (it->ty == NULL) {
			set(e, cx->prog->t_error, TLW0_MODE_VALUE);
			return;
		}
		set(e, it->ty, TLW0_MODE_LITERAL);
		return;
	}
	if (it != NULL && (it->kind == TLW0_I_FN || it->kind == TLW0_I_EXTERN_FN)) {
		tlw0_diag_error(D(cx), &e->loc, "E0209",
			"functions as values are not part of the stage-0 subset (tallow0); they arrive in tallow 0.5.0");
		set(e, cx->prog->t_error, TLW0_MODE_VALUE);
		return;
	}
	if (is_upper(e->name)) {
		/* a bare variant such as `Eof` or `Red` */
		e->kind = TLW0_E_CONSTRUCT;
		e->fields = tlw0_arena_ptr_array(cx->prog->arena);
		check_construct(cx, e, expect);
		return;
	}
	if (lookup_module(cx->mod, e->name) != NULL) {
		tlw0_diag_error(D(cx), &e->loc, "E0301", "`%s` is a module, not a value", e->name);
		set(e, cx->prog->t_error, TLW0_MODE_VALUE);
		return;
	}
	tlw0_diag_error(D(cx), &e->loc, "E0301", "unknown name `%s`", e->name);
	set(e, cx->prog->t_error, TLW0_MODE_VALUE);
}

static void
check_field(
	Ctx        *cx,
	Tlw0Expr   *e,
	Tlw0Type   *expect
){
	Tlw0Expr *a;
	Tlw0Type *t;
	Tlw0Field *f;

	a = e->a;
	/* module.CONST / module.Variant / Type.Variant */
	if (a->kind == TLW0_E_IDENT) {
		Tlw0Symbol *local;
		Scope *s;

		local = NULL;
		for (s = cx->scope; s != NULL && local == NULL; s = s->parent)
			local = g_hash_table_lookup(s->names, a->name);
		if (local == NULL) {
			Tlw0Module *m;
			Tlw0Item *it;

			m = lookup_module(cx->mod, a->name);
			if (m != NULL) {
				it = g_hash_table_lookup(m->names, e->name);
				if (it != NULL && it->kind == TLW0_I_CONST) {
					e->kind = TLW0_E_IDENT;
					e->sym = item_symbol(cx, it);
					set(e, it->ty != NULL ? it->ty : cx->prog->t_error, TLW0_MODE_LITERAL);
					return;
				}
				if (is_upper(e->name)) {
					e->kind = TLW0_E_CONSTRUCT;
					e->name = tlw0_arena_take(cx->prog->arena, g_strdup_printf("%s.%s", a->name, e->name));
					e->fields = tlw0_arena_ptr_array(cx->prog->arena);
					check_construct(cx, e, expect);
					return;
				}
				tlw0_diag_error(D(cx), &e->loc, "E0301", "module `%s` has no value `%s`", a->name, e->name);
				set(e, cx->prog->t_error, TLW0_MODE_VALUE);
				return;
			}
			if (is_upper(a->name) && is_upper(e->name)) {
				e->kind = TLW0_E_CONSTRUCT;
				e->name = tlw0_arena_take(cx->prog->arena, g_strdup_printf("%s.%s", a->name, e->name));
				e->fields = tlw0_arena_ptr_array(cx->prog->arena);
				check_construct(cx, e, expect);
				return;
			}
		}
	}
	check_expr(cx, a, NULL, TRUE);
	t = a->ty;
	if (is_error(t)) {
		set(e, cx->prog->t_error, TLW0_MODE_VALUE);
		return;
	}
	if (t->nullable) {
		tlw0_diag_error(D(cx), &e->loc, "E0408",
			"field `%s` read from a value that may be `none` (type `%s`)", e->name, tname(cx->prog, t));
		set(e, cx->prog->t_error, TLW0_MODE_VALUE);
		return;
	}
	if (t->kind == TLW0_T_GERROR) {
		if (strcmp(e->name, "message") == 0) {
			set(e, cx->prog->t_str, TLW0_MODE_BORROWED);
			return;
		}
		if (strcmp(e->name, "code") == 0) {
			set(e, cx->prog->t_i64, TLW0_MODE_VALUE);
			return;
		}
	}
	if (t->kind == TLW0_T_STRUCT) {
		f = find_field(t->item->fields, e->name);
		if (f != NULL) {
			set(e, f->ty, TLW0_MODE_BORROWED);
			return;
		}
	}
	if (t->kind == TLW0_T_SUM)
		tlw0_diag_error(D(cx), &e->loc, "E0307",
			"`%s` is a sum type: read its fields with `match`", t->item->name);
	else
		tlw0_diag_error(D(cx), &e->loc, "E0307", "type `%s` has no field `%s`", tname(cx->prog, t), e->name);
	set(e, cx->prog->t_error, TLW0_MODE_VALUE);
}

static void
check_binary(
	Ctx        *cx,
	Tlw0Expr   *e,
	Tlw0Type   *expect
){
	Tlw0Program *prog;
	Tlw0Expr *l;
	Tlw0Expr *r;
	Tlw0Op op;

	prog = cx->prog;
	l = e->a;
	r = e->b;
	op = e->op;
	if (op == TLW0_OP_AND || op == TLW0_OP_OR) {
		coerce(cx, l, prog->t_bool, FALSE, "the left operand");
		coerce(cx, r, prog->t_bool, FALSE, "the right operand");
		set(e, prog->t_bool, TLW0_MODE_VALUE);
		return;
	}
	/* an untyped literal takes the other side's type */
	if ((l->kind == TLW0_E_INT || l->kind == TLW0_E_FLOAT) && r->kind != TLW0_E_INT && r->kind != TLW0_E_FLOAT) {
		check_expr(cx, r, NULL, TRUE);
		check_expr(cx, l, r->ty, TRUE);
	} else if (l->kind == TLW0_E_NONE) {
		check_expr(cx, r, NULL, TRUE);
		check_expr(cx, l, r->ty, TRUE);
	} else {
		Tlw0Type *hint;

		hint = (op >= TLW0_OP_EQ && op <= TLW0_OP_GE) ? NULL : expect;
		check_expr(cx, l, hint, TRUE);
		check_expr(cx, r, l->ty, TRUE);
	}
	if (is_error(l->ty) || is_error(r->ty)) {
		set(e, (op >= TLW0_OP_EQ && op <= TLW0_OP_GE) ? prog->t_bool : prog->t_error, TLW0_MODE_VALUE);
		return;
	}
	switch (op) {
	case TLW0_OP_EQ:
	case TLW0_OP_NE:
		/* x == none / x != none on optionals */
		if ((l->kind == TLW0_E_NONE && r->ty->nullable) || (r->kind == TLW0_E_NONE && l->ty->nullable)) {
			set(e, prog->t_bool, TLW0_MODE_VALUE);
			return;
		}
		if (!tlw0_type_equal(l->ty, r->ty) || l->ty->nullable ||
		    !(tlw0_type_is_scalar(l->ty) || l->ty->kind == TLW0_T_STR)) {
			tlw0_diag_error(D(cx), &e->loc, "E0405", "cannot compare `%s` with `%s`",
				tname(prog, l->ty), tname(prog, r->ty));
		}
		set(e, prog->t_bool, TLW0_MODE_VALUE);
		return;
	case TLW0_OP_LT:
	case TLW0_OP_LE:
	case TLW0_OP_GT:
	case TLW0_OP_GE:
		if (!tlw0_type_equal(l->ty, r->ty) || l->ty->nullable ||
		    !(tlw0_type_is_int(l->ty) || tlw0_type_is_float(l->ty) || l->ty->kind == TLW0_T_STR)) {
			tlw0_diag_error(D(cx), &e->loc, "E0405", "cannot order `%s` and `%s`",
				tname(prog, l->ty), tname(prog, r->ty));
		}
		set(e, prog->t_bool, TLW0_MODE_VALUE);
		return;
	case TLW0_OP_ADD:
	case TLW0_OP_SUB:
	case TLW0_OP_MUL:
	case TLW0_OP_DIV:
	case TLW0_OP_MOD:
		if (!tlw0_type_equal(l->ty, r->ty) || l->ty->nullable ||
		    !(tlw0_type_is_int(l->ty) || (tlw0_type_is_float(l->ty) && op != TLW0_OP_MOD))) {
			tlw0_diag_error(D(cx), &e->loc, "E0405", "invalid operands `%s` and `%s`%s",
				tname(prog, l->ty), tname(prog, r->ty),
				l->ty->kind == TLW0_T_STR ? " (join strings with interpolation: \"${a}${b}\")" : "");
			set(e, prog->t_error, TLW0_MODE_VALUE);
			return;
		}
		set(e, l->ty, TLW0_MODE_VALUE);
		return;
	default:
		/* bitwise */
		if (!tlw0_type_equal(l->ty, r->ty) || !tlw0_type_is_int(l->ty) || l->ty->nullable) {
			tlw0_diag_error(D(cx), &e->loc, "E0405", "bitwise operators need two integers of one type");
			set(e, prog->t_error, TLW0_MODE_VALUE);
			return;
		}
		set(e, l->ty, TLW0_MODE_VALUE);
		return;
	}
}

static void
check_expr(
	Ctx        *cx,
	Tlw0Expr   *e,
	Tlw0Type   *expect,
	gboolean    want_value
){
	Tlw0Program *prog;

	prog = cx->prog;
	switch (e->kind) {
	case TLW0_E_INT:
		if (expect != NULL && tlw0_type_is_float(expect) && !expect->nullable) {
			e->kind = TLW0_E_FLOAT;
			e->fval = (gdouble)e->ival;
			set(e, tlw0_type_strip_null(prog, expect), TLW0_MODE_VALUE);
		} else if (expect != NULL && tlw0_type_is_int(expect)) {
			set(e, tlw0_type_strip_null(prog, expect), TLW0_MODE_VALUE);
			if ((expect->kind == TLW0_T_U8 && (e->ival < 0 || e->ival > 255)) ||
			    (expect->kind >= TLW0_T_U8 && expect->kind <= TLW0_T_U64 && e->ival < 0 && !e->is_unsigned_lit))
				tlw0_diag_error(D(cx), &e->loc, "E0401", "literal %" G_GINT64_FORMAT " does not fit `%s`",
					e->ival, tname(prog, expect));
		} else {
			set(e, e->is_unsigned_lit ? mk_type(prog, TLW0_T_U64) : prog->t_i64, TLW0_MODE_VALUE);
		}
		break;
	case TLW0_E_FLOAT:
		if (expect != NULL && expect->kind == TLW0_T_F32)
			set(e, mk_type(prog, TLW0_T_F32), TLW0_MODE_VALUE);
		else
			set(e, prog->t_f64, TLW0_MODE_VALUE);
		break;
	case TLW0_E_CHAR:
		set(e, prog->t_u8, TLW0_MODE_VALUE);
		break;
	case TLW0_E_BOOL:
		set(e, prog->t_bool, TLW0_MODE_VALUE);
		break;
	case TLW0_E_STRING:
		check_string(cx, e);
		break;
	case TLW0_E_NONE:
		if (expect == NULL || is_error(expect)) {
			tlw0_diag_error(D(cx), &e->loc, "E0406", "cannot tell which type this `none` has; annotate it");
			set(e, prog->t_error, TLW0_MODE_VALUE);
		} else {
			e->ty = tlw0_type_with_null(prog, expect);
			e->mode = TLW0_MODE_VALUE;
			if (e->ty->kind == TLW0_T_ENUM && !g_ptr_array_find(prog->opt_enums, e->ty->item, NULL))
				g_ptr_array_add(prog->opt_enums, e->ty->item);
		}
		break;
	case TLW0_E_SOME: {
		Tlw0Type *inner;

		inner = expect != NULL ? tlw0_type_strip_null(prog, expect) : NULL;
		check_expr(cx, e->a, inner, TRUE);
		if (e->a->ty->nullable)
			tlw0_diag_error(D(cx), &e->loc, "E0401", "`some` wraps a value that is already optional");
		e->ty = tlw0_type_with_null(prog, e->a->ty);
		e->mode = tlw0_type_is_pointer(e->ty) ? e->a->mode : TLW0_MODE_VALUE;
		if (e->ty->kind == TLW0_T_ENUM && !g_ptr_array_find(prog->opt_enums, e->ty->item, NULL))
			g_ptr_array_add(prog->opt_enums, e->ty->item);
		break;
	}
	case TLW0_E_IDENT:
		check_ident(cx, e, expect);
		break;
	case TLW0_E_FIELD:
		check_field(cx, e, expect);
		break;
	case TLW0_E_CALL:
		check_call(cx, e);
		break;
	case TLW0_E_INDEX: {
		Tlw0Type *t;

		check_expr(cx, e->a, NULL, TRUE);
		t = e->a->ty;
		if (is_error(t)) {
			check_expr(cx, e->b, NULL, TRUE);
			set(e, prog->t_error, TLW0_MODE_VALUE);
			break;
		}
		if (t->nullable) {
			tlw0_diag_error(D(cx), &e->loc, "E0408", "indexing a value that may be `none`");
			set(e, prog->t_error, TLW0_MODE_VALUE);
			break;
		}
		if (t->kind == TLW0_T_STR) {
			coerce(cx, e->b, prog->t_i64, FALSE, "the index");
			set(e, prog->t_u8, TLW0_MODE_VALUE);
		} else if (t->kind == TLW0_T_ARRAY) {
			coerce(cx, e->b, prog->t_i64, FALSE, "the index");
			set(e, t->elem, TLW0_MODE_BORROWED);
		} else if (t->kind == TLW0_T_MAP) {
			coerce(cx, e->b, t->key, FALSE, "the key");
			e->ty = tlw0_type_with_null(prog, t->elem);
			e->mode = tlw0_type_is_pointer(t->elem) ? TLW0_MODE_BORROWED : TLW0_MODE_VALUE;
			if (e->ty->kind == TLW0_T_ENUM && !g_ptr_array_find(prog->opt_enums, e->ty->item, NULL))
				g_ptr_array_add(prog->opt_enums, e->ty->item);
		} else {
			tlw0_diag_error(D(cx), &e->loc, "E0404", "cannot index a value of type `%s`", tname(prog, t));
			set(e, prog->t_error, TLW0_MODE_VALUE);
		}
		break;
	}
	case TLW0_E_SLICE:
		check_expr(cx, e->a, NULL, TRUE);
		coerce(cx, e->b, prog->t_i64, FALSE, "the slice start");
		if (e->c != NULL)
			coerce(cx, e->c, prog->t_i64, FALSE, "the slice end");
		if (!is_error(e->a->ty) && (e->a->ty->kind != TLW0_T_STR || e->a->ty->nullable)) {
			tlw0_diag_error(D(cx), &e->loc, "E0404", "only strings can be sliced, not `%s`",
				tname(prog, e->a->ty));
		}
		set(e, prog->t_str, TLW0_MODE_OWNED);
		break;
	case TLW0_E_UNARY:
		if (e->op == TLW0_OP_NOT) {
			coerce(cx, e->a, prog->t_bool, FALSE, "the operand of `!`");
			set(e, prog->t_bool, TLW0_MODE_VALUE);
		} else {
			check_expr(cx, e->a, expect, TRUE);
			if (!is_error(e->a->ty) && (e->a->ty->nullable ||
			    !(tlw0_type_is_int(e->a->ty) || (e->op == TLW0_OP_NEG && tlw0_type_is_float(e->a->ty))))) {
				tlw0_diag_error(D(cx), &e->loc, "E0405", "invalid operand `%s`", tname(prog, e->a->ty));
			}
			set(e, e->a->ty, TLW0_MODE_VALUE);
		}
		break;
	case TLW0_E_BINARY:
		check_binary(cx, e, expect);
		break;
	case TLW0_E_CAST: {
		Tlw0Type *to;
		Tlw0Type *from;

		to = resolve_type(cx, e->type_expr);
		check_expr(cx, e->a, to, TRUE);
		from = e->a->ty;
		if (!is_error(from) && !is_error(to) &&
		    !((tlw0_type_is_int(from) || tlw0_type_is_float(from) || from->kind == TLW0_T_BOOL ||
		       from->kind == TLW0_T_ENUM) && (tlw0_type_is_int(to) || tlw0_type_is_float(to)) &&
		      !from->nullable && !to->nullable)) {
			tlw0_diag_error(D(cx), &e->loc, "E0414", "cannot cast `%s` to `%s`",
				tname(prog, from), tname(prog, to));
		}
		set(e, to, TLW0_MODE_VALUE);
		break;
	}
	case TLW0_E_TRY:
		if (e->a->kind == TLW0_E_CALL)
			e->a->try_target = TRUE;
		check_expr(cx, e->a, expect, TRUE);
		if (cx->fn == NULL || !cx->fn->fallible)
			tlw0_diag_error(D(cx), &e->loc, "E0415",
				"`?` passes errors to the caller: the enclosing function must be declared `! GError`");
		if (e->a->kind != TLW0_E_CALL || !e->a->fallible_call) {
			if (!is_error(e->a->ty))
				tlw0_diag_error(D(cx), &e->loc, "E0417", "`?` needs a call to a function declared `! GError`");
		}
		e->ty = e->a->ty;
		e->mode = e->a->mode;
		break;
	case TLW0_E_COALESCE: {
		Tlw0Type *inner;

		check_expr(cx, e->a, expect != NULL ? tlw0_type_with_null(prog, expect) : NULL, TRUE);
		if (is_error(e->a->ty)) {
			check_expr(cx, e->b, NULL, TRUE);
			set(e, prog->t_error, TLW0_MODE_VALUE);
			break;
		}
		if (!e->a->ty->nullable) {
			tlw0_diag_error(D(cx), &e->loc, "E0401", "the left side of `??` is never `none` (type `%s`)",
				tname(prog, e->a->ty));
			inner = e->a->ty;
		} else {
			inner = tlw0_type_strip_null(prog, e->a->ty);
		}
		check_expr(cx, e->b, inner, TRUE);
		if (!assignable(cx, e->b->ty, e->b->ty->nullable ? e->a->ty : inner)) {
			tlw0_diag_error(D(cx), &e->b->loc, "E0401", "`??` default: expected `%s`, found `%s`",
				tname(prog, inner), tname(prog, e->b->ty));
		}
		e->ty = e->b->ty->nullable ? e->a->ty : inner;
		e->mode = tlw0_type_is_pointer(inner) ? merge_mode(e->a->mode, e->b->mode) : TLW0_MODE_VALUE;
		if (e->mode == TLW0_MODE_LOCAL_OWN)
			e->mode = TLW0_MODE_BORROWED;
		if (e->mode == TLW0_MODE_OWNED &&
		    ((e->a->mode == TLW0_MODE_BORROWED) || (e->b->mode == TLW0_MODE_BORROWED) ||
		     e->a->mode == TLW0_MODE_LOCAL_OWN || e->b->mode == TLW0_MODE_LOCAL_OWN)) {
			tlw0_diag_error(D(cx), &e->loc, "E0601",
				"`??` mixes an owned and a borrowed value; `.dup()` the borrowed side");
		}
		break;
	}
	case TLW0_E_CONSTRUCT:
		check_construct(cx, e, expect);
		break;
	case TLW0_E_ARRAY: {
		Tlw0Type *at;
		guint i;

		at = mk_type(prog, TLW0_T_ARRAY);
		if (expect != NULL && expect->kind == TLW0_T_ARRAY) {
			at->elem = expect->elem;
			at->elem_own = expect->elem_own;
		} else if (e->args->len > 0) {
			Tlw0Expr *first;

			first = g_ptr_array_index(e->args, 0);
			check_expr(cx, first, NULL, TRUE);
			at->elem = first->ty;
			at->elem_own = TRUE;
		} else {
			tlw0_diag_error(D(cx), &e->loc, "E0406", "cannot tell the element type of `[]`; annotate it");
			at->elem = prog->t_error;
		}
		for (i = 0; i < e->args->len; i++)
			coerce(cx, g_ptr_array_index(e->args, i), at->elem, at->elem_own, "an array element");
		e->elem_hint = at;
		set(e, at, TLW0_MODE_OWNED);
		break;
	}
	case TLW0_E_MAP: {
		Tlw0Type *mt;
		guint i;

		mt = mk_type(prog, TLW0_T_MAP);
		if (expect != NULL && expect->kind == TLW0_T_MAP) {
			mt->key = expect->key;
			mt->elem = expect->elem;
			mt->elem_own = expect->elem_own;
		} else if (e->keys->len > 0) {
			Tlw0Expr *k;
			Tlw0Expr *v;

			k = g_ptr_array_index(e->keys, 0);
			v = g_ptr_array_index(e->args, 0);
			check_expr(cx, k, NULL, TRUE);
			check_expr(cx, v, NULL, TRUE);
			mt->key = k->ty;
			mt->elem = v->ty;
			mt->elem_own = TRUE;
		} else {
			tlw0_diag_error(D(cx), &e->loc, "E0406", "cannot tell the type of `{}`; annotate it");
			mt->key = prog->t_error;
			mt->elem = prog->t_error;
		}
		if (mt->key->kind != TLW0_T_STR && mt->key->kind != TLW0_T_I64 && !is_error(mt->key))
			tlw0_diag_error(D(cx), &e->loc, "E0401", "map keys must be `str` or `i64`");
		for (i = 0; i < e->keys->len; i++) {
			coerce(cx, g_ptr_array_index(e->keys, i), mt->key, FALSE, "a map key");
			coerce(cx, g_ptr_array_index(e->args, i), mt->elem, mt->elem_own, "a map value");
		}
		e->elem_hint = mt;
		set(e, mt, TLW0_MODE_OWNED);
		break;
	}
	case TLW0_E_MATCH:
		check_match(cx, e, expect, want_value);
		break;
	case TLW0_E_IS: {
		Tlw0Item *sum;
		gint idx;

		check_expr(cx, e->a, NULL, TRUE);
		set(e, prog->t_bool, TLW0_MODE_VALUE);
		if (is_error(e->a->ty))
			break;
		if ((e->a->ty->kind != TLW0_T_SUM && e->a->ty->kind != TLW0_T_ENUM) || e->a->ty->nullable) {
			tlw0_diag_error(D(cx), &e->loc, "E0405", "`is` tests a sum type, not `%s`",
				tname(prog, e->a->ty));
			break;
		}
		if (!find_variant(cx, e->name, e->a->ty, &e->loc, &sum, &idx) || sum != e->a->ty->item) {
			tlw0_diag_error(D(cx), &e->loc, "E0306", "`%s` has no variant `%s`",
				e->a->ty->item->name, e->name);
			break;
		}
		e->variant_of = sum;
		e->variant_idx = idx;
		break;
	}
	case TLW0_E_INLINE: {
		Tlw0Type *rt;
		guint i;

		if (e->lang == NULL || strcmp(e->lang, "c") != 0) {
			if (e->lang != NULL && (strcmp(e->lang, "lua") == 0 || strcmp(e->lang, "bash") == 0))
				tlw0_diag_error(D(cx), &e->loc, "E0209",
					"`inline %s` is not part of the stage-0 subset (tallow0); it arrives in tallow 0.10.0",
					e->lang);
			else
				tlw0_diag_error(D(cx), &e->loc, "E0702", "unknown inline language `%s`",
					e->lang != NULL ? e->lang : "?");
		}
		e->args = tlw0_arena_ptr_array(prog->arena);
		for (i = 0; i < e->bind_names->len; i++) {
			Tlw0Expr *id;

			id = tlw0_expr_new(prog->arena, TLW0_E_IDENT, &e->loc);
			id->name = g_ptr_array_index(e->bind_names, i);
			check_expr(cx, id, NULL, TRUE);
			g_ptr_array_add(e->args, id);
		}
		rt = resolve_type(cx, e->type_expr);
		set(e, rt, slot_own(e->type_expr, rt, FALSE) ? TLW0_MODE_OWNED : TLW0_MODE_BORROWED);
		break;
	}
	case TLW0_E_BLOCK:
		push_scope(cx);
		check_block(cx, e->block);
		if (e->value != NULL) {
			check_expr(cx, e->value, expect, want_value);
			e->ty = e->value->ty;
			e->mode = e->value->mode;
			if (e->mode == TLW0_MODE_LOCAL_OWN)
				e->mode = TLW0_MODE_OWNED;
		} else if (block_diverges(e->block)) {
			set(e, prog->t_never, TLW0_MODE_VALUE);
		} else {
			set(e, prog->t_unit, TLW0_MODE_VALUE);
		}
		pop_scope(cx);
		break;
	}
	if (e->ty == NULL)
		set(e, prog->t_error, TLW0_MODE_VALUE);
}

/* ---------------------------------------------------------------------------
 * Patterns and match
 * ------------------------------------------------------------------------- */

static gboolean
pat_irrefutable(
	Tlw0Pattern    *p
){
	return p->kind == TLW0_P_WILD || p->kind == TLW0_P_BIND;
}

/* every field sub-pattern binds or ignores: the arm covers its variant */
static gboolean
variant_pat_total(
	Tlw0Pattern    *p
){
	guint i;

	for (i = 0; i < p->fields->len; i++) {
		Tlw0FieldPat *fp;

		fp = g_ptr_array_index(p->fields, i);
		if (fp->pat != NULL && !pat_irrefutable(fp->pat))
			return FALSE;
	}
	return TRUE;
}

static void
bind_pattern(
	Ctx            *cx,
	Tlw0Pattern    *p,
	Tlw0Type       *ty,
	gboolean        own
){
	p->sym = declare_local(cx, p->name, ty, own, FALSE, TLW0_SYM_LOCAL);
	p->sym->is_match_binding = TRUE;
}

static void
check_pattern(
	Ctx            *cx,
	Tlw0Pattern    *p,
	Tlw0Type       *ty
){
	Tlw0Program *prog;

	prog = cx->prog;
	switch (p->kind) {
	case TLW0_P_WILD:
		return;
	case TLW0_P_BIND:
		bind_pattern(cx, p, ty, FALSE);
		return;
	case TLW0_P_INT:
		if (!is_error(ty) && (!tlw0_type_is_int(ty) || ty->nullable))
			tlw0_diag_error(D(cx), &p->loc, "E0503", "an integer pattern cannot match `%s`", tname(prog, ty));
		return;
	case TLW0_P_CHAR:
		if (!is_error(ty) && (ty->kind != TLW0_T_U8 || ty->nullable))
			tlw0_diag_error(D(cx), &p->loc, "E0503", "a character pattern matches `u8`, not `%s`", tname(prog, ty));
		return;
	case TLW0_P_STRING:
		if (!is_error(ty) && (ty->kind != TLW0_T_STR || ty->nullable))
			tlw0_diag_error(D(cx), &p->loc, "E0503", "a string pattern cannot match `%s`", tname(prog, ty));
		return;
	case TLW0_P_BOOL:
		if (!is_error(ty) && (ty->kind != TLW0_T_BOOL || ty->nullable))
			tlw0_diag_error(D(cx), &p->loc, "E0503", "a bool pattern cannot match `%s`", tname(prog, ty));
		return;
	case TLW0_P_NONE:
		if (!is_error(ty) && !ty->nullable)
			tlw0_diag_error(D(cx), &p->loc, "E0503", "`none` cannot match `%s`, which is never none",
				tname(prog, ty));
		return;
	case TLW0_P_SOME:
		if (!is_error(ty) && !ty->nullable) {
			tlw0_diag_error(D(cx), &p->loc, "E0503", "`some` cannot match `%s`, which is never none",
				tname(prog, ty));
			check_pattern(cx, p->sub, ty);
			return;
		}
		check_pattern(cx, p->sub, is_error(ty) ? ty : tlw0_type_strip_null(prog, ty));
		return;
	case TLW0_P_OK:
	case TLW0_P_ERR:
		tlw0_diag_error(D(cx), &p->loc, "E0503", "`%s` patterns match a call to a `! GError` function",
			p->kind == TLW0_P_OK ? "ok" : "err");
		return;
	case TLW0_P_VARIANT: {
		Tlw0Item *sum;
		gint idx;
		Tlw0Variant *v;
		guint i;

		if (is_error(ty))
			return;
		if ((ty->kind != TLW0_T_SUM && ty->kind != TLW0_T_ENUM) || ty->nullable) {
			tlw0_diag_error(D(cx), &p->loc, "E0503", "variant pattern `%s` cannot match `%s`",
				p->name, tname(prog, ty));
			return;
		}
		if (!find_variant(cx, p->name, ty, &p->loc, &sum, &idx) || sum != ty->item) {
			tlw0_diag_error(D(cx), &p->loc, "E0306", "`%s` has no variant `%s`", ty->item->name, p->name);
			return;
		}
		p->variant_of = sum;
		p->variant_idx = idx;
		v = variant_at(sum, idx);
		for (i = 0; i < p->fields->len; i++) {
			Tlw0FieldPat *fp;
			Tlw0Field *f;

			fp = g_ptr_array_index(p->fields, i);
			f = find_field(v->fields, fp->name);
			if (f == NULL) {
				tlw0_diag_error(D(cx), &fp->loc, "E0307", "variant `%s` has no field `%s`", v->name, fp->name);
				continue;
			}
			if (fp->pat == NULL) {
				Tlw0Pattern *bp;

				bp = tlw0_pattern_new(prog->arena, TLW0_P_BIND, &fp->loc);
				bp->name = fp->name;
				fp->pat = bp;
			}
			check_pattern(cx, fp->pat, f->ty);
		}
		return;
	}
	}
}

/* is this match an ok/err match over a fallible call? */
static gboolean
is_result_match(
	Tlw0Expr   *e
){
	guint i;

	for (i = 0; i < e->arms->len; i++) {
		Tlw0MatchArm *arm;

		arm = g_ptr_array_index(e->arms, i);
		if (arm->pat->kind == TLW0_P_OK || arm->pat->kind == TLW0_P_ERR)
			return TRUE;
	}
	return FALSE;
}

static void
check_exhaustive(
	Ctx        *cx,
	Tlw0Expr   *e,
	Tlw0Type   *ty,
	gboolean    result
){
	gboolean all;
	gboolean *seen;
	guint nseen;
	guint i;
	GString *missing;

	if (is_error(ty))
		return;
	all = FALSE;
	/* slots: sum variants, or [true,false], or [some,none], or [ok,err] */
	if (result)
		nseen = 2;
	else if (ty->nullable)
		nseen = 2;
	else if (ty->kind == TLW0_T_SUM || ty->kind == TLW0_T_ENUM)
		nseen = ty->item->variants->len;
	else if (ty->kind == TLW0_T_BOOL)
		nseen = 2;
	else
		nseen = 0;
	seen = g_new0(gboolean, nseen + 1);
	for (i = 0; i < e->arms->len; i++) {
		Tlw0MatchArm *arm;
		Tlw0Pattern *p;
		gint slot;

		arm = g_ptr_array_index(e->arms, i);
		p = arm->pat;
		if (all) {
			tlw0_diag_error(D(cx), &arm->loc, "E0502", "this arm can never be reached: an earlier arm matches everything");
			continue;
		}
		if (arm->guard != NULL)
			continue;
		slot = -1;
		if (pat_irrefutable(p)) {
			all = TRUE;
			continue;
		}
		if (result) {
			if (p->kind == TLW0_P_OK && pat_irrefutable(p->sub))
				slot = 0;
			else if (p->kind == TLW0_P_ERR && pat_irrefutable(p->sub))
				slot = 1;
		} else if (ty->nullable) {
			if (p->kind == TLW0_P_SOME && pat_irrefutable(p->sub))
				slot = 0;
			else if (p->kind == TLW0_P_NONE)
				slot = 1;
		} else if (p->kind == TLW0_P_VARIANT && p->variant_idx >= 0 && variant_pat_total(p)) {
			slot = p->variant_idx;
		} else if (p->kind == TLW0_P_BOOL) {
			slot = p->bval ? 0 : 1;
		}
		if (slot >= 0) {
			if (seen[slot])
				tlw0_diag_error(D(cx), &arm->loc, "E0502", "this arm can never be reached: an earlier arm covers it");
			seen[slot] = TRUE;
		}
	}
	if (!all) {
		missing = g_string_new(NULL);
		if (nseen == 0) {
			g_string_append(missing, "_");
		} else {
			for (i = 0; i < nseen; i++) {
				const gchar *n;

				if (seen[i])
					continue;
				if (result)
					n = i == 0 ? "ok _" : "err _";
				else if (ty->nullable)
					n = i == 0 ? "some _" : "none";
				else if (ty->kind == TLW0_T_BOOL)
					n = i == 0 ? "true" : "false";
				else
					n = variant_at(ty->item, (gint)i)->name;
				if (missing->len > 0)
					g_string_append(missing, ", ");
				g_string_append(missing, n);
			}
		}
		if (missing->len > 0)
			tlw0_diag_error(D(cx), &e->loc, "E0501", "non-exhaustive match: missing %s", missing->str);
		g_string_free(missing, TRUE);
	}
	g_free(seen);
}

static gboolean
expr_has_pre(
	Tlw0Expr   *e
);

static void
check_match(
	Ctx        *cx,
	Tlw0Expr   *e,
	Tlw0Type   *expect,
	gboolean    want_value
){
	Tlw0Program *prog;
	gboolean result;
	Tlw0Type *scrut_ty;
	Tlw0Type *rty;
	Tlw0Mode rmode;
	gboolean first;
	guint i;

	prog = cx->prog;
	result = is_result_match(e);
	if (result) {
		if (e->a->kind == TLW0_E_CALL)
			e->a->try_target = TRUE;
		check_expr(cx, e->a, NULL, TRUE);
		if (e->a->kind != TLW0_E_CALL || !e->a->fallible_call)
			tlw0_diag_error(D(cx), &e->a->loc, "E0417",
				"`ok`/`err` arms need the scrutinee to be a call to a `! GError` function");
	} else {
		check_expr(cx, e->a, NULL, TRUE);
	}
	scrut_ty = e->a->ty;
	rty = NULL;
	rmode = TLW0_MODE_VALUE;
	first = TRUE;
	for (i = 0; i < e->arms->len; i++) {
		Tlw0MatchArm *arm;
		Tlw0Expr *body;

		arm = g_ptr_array_index(e->arms, i);
		push_scope(cx);
		if (result) {
			Tlw0Pattern *p;

			p = arm->pat;
			if (p->kind == TLW0_P_OK) {
				if (p->sub->kind == TLW0_P_BIND)
					bind_pattern(cx, p->sub, scrut_ty, e->a->mode == TLW0_MODE_OWNED);
				else if (p->sub->kind != TLW0_P_WILD)
					check_pattern(cx, p->sub, scrut_ty);
			} else if (p->kind == TLW0_P_ERR) {
				if (p->sub->kind == TLW0_P_BIND)
					bind_pattern(cx, p->sub, prog->t_gerror, TRUE);
				else if (p->sub->kind != TLW0_P_WILD)
					tlw0_diag_error(D(cx), &p->sub->loc, "E0504", "an `err` arm binds a name or `_`");
			} else if (!pat_irrefutable(p)) {
				tlw0_diag_error(D(cx), &p->loc, "E0503", "arms of an ok/err match are `ok ...`, `err ...` or `_`");
			}
		} else {
			check_pattern(cx, arm->pat, scrut_ty);
		}
		if (arm->guard != NULL) {
			coerce(cx, arm->guard, prog->t_bool, FALSE, "the guard");
			if (expr_has_pre(arm->guard))
				tlw0_diag_error(D(cx), &arm->guard->loc, "E0504",
					"a guard must be a simple expression (no match, `?` or inline block)");
		}
		body = arm->body;
		if (want_value) {
			check_expr(cx, body, rty != NULL ? rty : expect, TRUE);
			if (body->kind == TLW0_E_BLOCK && body->value == NULL && body->ty->kind != TLW0_T_NEVER &&
			    !(expect != NULL && expect->kind == TLW0_T_UNIT)) {
				tlw0_diag_error(D(cx), &body->loc, "E0505",
					"this block arm produces no value: end it with an expression (no `;`) or `return`");
			}
			if (body->ty->kind != TLW0_T_NEVER && !is_error(body->ty)) {
				if (rty == NULL || (rty->kind == TLW0_T_ERROR)) {
					rty = body->ty;
					rmode = body->mode;
				} else if (!assignable(cx, body->ty, rty)) {
					if (assignable(cx, rty, body->ty)) {
						rty = body->ty;
					} else {
						tlw0_diag_error(D(cx), &body->loc, "E0401",
							"match arms disagree: `%s` and `%s`", tname(prog, rty), tname(prog, body->ty));
					}
				}
				if (!first)
					rmode = merge_mode(rmode, body->mode);
				first = FALSE;
			}
		} else {
			check_expr(cx, body, NULL, FALSE);
		}
		pop_scope(cx);
	}
	check_exhaustive(cx, e, scrut_ty, result);
	if (want_value) {
		if (rty == NULL) {
			gboolean all_never;

			all_never = e->arms->len > 0;
			for (i = 0; i < e->arms->len; i++)
				if (((Tlw0MatchArm *)g_ptr_array_index(e->arms, i))->body->ty->kind != TLW0_T_NEVER)
					all_never = FALSE;
			rty = all_never ? prog->t_never : (expect != NULL ? expect : prog->t_unit);
		}
		if (rmode == TLW0_MODE_LOCAL_OWN)
			rmode = TLW0_MODE_OWNED;
		/* mixing owned and borrowed arm values: borrowed ones must be dup'd */
		if (rmode == TLW0_MODE_OWNED && tlw0_type_is_pointer(rty)) {
			for (i = 0; i < e->arms->len; i++) {
				Tlw0Expr *body;

				body = ((Tlw0MatchArm *)g_ptr_array_index(e->arms, i))->body;
				if (body->mode == TLW0_MODE_BORROWED && body->ty->kind != TLW0_T_NEVER)
					tlw0_diag_error(D(cx), &body->loc, "E0601",
						"other arms produce an owned value; `.dup()` this borrowed one");
			}
		}
		set(e, rty, rmode);
	} else {
		set(e, prog->t_unit, TLW0_MODE_VALUE);
	}
}

/* does evaluating @e need statements before it (match, ?, inline, block)? */
static gboolean
expr_has_pre(
	Tlw0Expr   *e
){
	guint i;

	if (e == NULL)
		return FALSE;
	switch (e->kind) {
	case TLW0_E_MATCH:
	case TLW0_E_TRY:
	case TLW0_E_BLOCK:
	case TLW0_E_ARRAY:
	case TLW0_E_MAP:
		return TRUE;
	case TLW0_E_STRING:
		for (i = 0; i < e->parts->len; i++)
			if (expr_has_pre(((Tlw0StrPart *)g_ptr_array_index(e->parts, i))->expr))
				return TRUE;
		return FALSE;
	default:
		break;
	}
	if (expr_has_pre(e->a) || expr_has_pre(e->b) || expr_has_pre(e->c))
		return TRUE;
	if (e->args != NULL)
		for (i = 0; i < e->args->len; i++)
			if (expr_has_pre(g_ptr_array_index(e->args, i)))
				return TRUE;
	if (e->fields != NULL)
		for (i = 0; i < e->fields->len; i++)
			if (expr_has_pre(((Tlw0FieldInit *)g_ptr_array_index(e->fields, i))->value))
				return TRUE;
	return FALSE;
}

/* ---------------------------------------------------------------------------
 * Statements
 * ------------------------------------------------------------------------- */

static gboolean
expr_diverges(
	Tlw0Expr   *e
){
	guint i;

	if (e == NULL || e->ty == NULL)
		return FALSE;
	if (e->ty->kind == TLW0_T_NEVER)
		return TRUE;
	if (e->kind == TLW0_E_MATCH) {
		if (e->arms->len == 0)
			return FALSE;
		for (i = 0; i < e->arms->len; i++) {
			Tlw0Expr *b;

			b = ((Tlw0MatchArm *)g_ptr_array_index(e->arms, i))->body;
			if (!expr_diverges(b))
				return FALSE;
		}
		return TRUE;
	}
	if (e->kind == TLW0_E_BLOCK)
		return block_diverges(e->block) || expr_diverges(e->value);
	return FALSE;
}

static gboolean
contains_break(
	Tlw0Block  *b
){
	guint i;

	for (i = 0; i < b->stmts->len; i++) {
		Tlw0Stmt *s;

		s = g_ptr_array_index(b->stmts, i);
		if (s->kind == TLW0_S_BREAK)
			return TRUE;
		if (s->kind == TLW0_S_IF) {
			Tlw0Stmt *x;

			for (x = s; x != NULL; x = x->else_) {
				if (x->body != NULL && contains_break(x->body))
					return TRUE;
				if (x->kind == TLW0_S_BLOCK)
					break;
			}
		}
		if (s->kind == TLW0_S_BLOCK && contains_break(s->body))
			return TRUE;
		if (s->kind == TLW0_S_EXPR && s->expr->kind == TLW0_E_MATCH) {
			guint j;

			for (j = 0; j < s->expr->arms->len; j++) {
				Tlw0Expr *body;

				body = ((Tlw0MatchArm *)g_ptr_array_index(s->expr->arms, j))->body;
				if (body->kind == TLW0_E_BLOCK && contains_break(body->block))
					return TRUE;
			}
		}
	}
	return FALSE;
}

static gboolean
stmt_diverges(
	Tlw0Stmt   *s
){
	switch (s->kind) {
	case TLW0_S_RETURN:
	case TLW0_S_BREAK:
	case TLW0_S_CONTINUE:
		return TRUE;
	case TLW0_S_EXPR:
		return expr_diverges(s->expr);
	case TLW0_S_BLOCK:
		return block_diverges(s->body);
	case TLW0_S_IF:
		if (s->else_ == NULL)
			return FALSE;
		return block_diverges(s->body) && stmt_diverges(s->else_);
	case TLW0_S_WHILE:
		/* `while true { ... }` without a break never falls through */
		return s->expr->kind == TLW0_E_BOOL && s->expr->bval && !contains_break(s->body);
	default:
		return FALSE;
	}
}

static gboolean
block_diverges(
	Tlw0Block  *b
){
	guint i;

	for (i = 0; i < b->stmts->len; i++)
		if (stmt_diverges(g_ptr_array_index(b->stmts, i)))
			return TRUE;
	return FALSE;
}

static void check_stmt(Ctx *cx, Tlw0Stmt *s);

static void
check_block(
	Ctx        *cx,
	Tlw0Block  *b
){
	guint i;

	for (i = 0; i < b->stmts->len; i++)
		check_stmt(cx, g_ptr_array_index(b->stmts, i));
}

static void
check_assign(
	Ctx        *cx,
	Tlw0Stmt   *s
){
	Tlw0Expr *t;
	Tlw0Program *prog;

	prog = cx->prog;
	t = s->expr2;
	if (t->kind == TLW0_E_IDENT) {
		check_expr(cx, t, NULL, TRUE);
		if (t->sym != NULL && t->sym->kind == TLW0_SYM_ITEM) {
			tlw0_diag_error(D(cx), &t->loc, "E0407", "cannot assign to the constant `%s`", t->name);
			return;
		}
		if (t->sym != NULL && !t->sym->mutable_) {
			tlw0_diag_error(D(cx), &t->loc, "E0407", "`%s` is immutable; declare it with `var`", t->name);
		}
	} else if (t->kind == TLW0_E_FIELD || t->kind == TLW0_E_INDEX) {
		check_expr(cx, t, NULL, TRUE);
		if (t->kind == TLW0_E_FIELD && t->a->ty != NULL && t->a->ty->kind == TLW0_T_GERROR)
			tlw0_diag_error(D(cx), &t->loc, "E0207", "GError fields are read-only");
	} else {
		check_expr(cx, t, NULL, TRUE);
		return;
	}
	if (is_error(t->ty)) {
		check_expr(cx, s->expr, NULL, TRUE);
		return;
	}
	if (s->compound) {
		coerce(cx, s->expr, t->ty, FALSE, "the right-hand side");
		if (!(tlw0_type_is_int(t->ty) || (tlw0_type_is_float(t->ty) && s->op != TLW0_OP_MOD)) ||
		    t->ty->nullable)
			tlw0_diag_error(D(cx), &s->loc, "E0405", "compound assignment needs a number, not `%s`",
				tname(prog, t->ty));
		return;
	}
	if (t->kind == TLW0_E_INDEX) {
		Tlw0Type *ct;

		ct = t->a->ty;
		if (ct->kind == TLW0_T_MAP) {
			coerce(cx, s->expr, ct->elem, ct->elem_own, "the map value");
		} else if (ct->kind == TLW0_T_ARRAY) {
			coerce(cx, s->expr, ct->elem, ct->elem_own, "the array element");
		} else {
			tlw0_diag_error(D(cx), &t->loc, "E0207", "cannot assign into a `%s`", tname(prog, ct));
		}
		return;
	}
	if (t->kind == TLW0_E_FIELD) {
		Tlw0Field *f;

		f = t->a->ty->kind == TLW0_T_STRUCT ? find_field(t->a->ty->item->fields, t->name) : NULL;
		coerce(cx, s->expr, t->ty, f != NULL && f->own, "the field value");
		if (f != NULL && !f->own && s->expr->mode == TLW0_MODE_OWNED)
			tlw0_diag_error(D(cx), &s->expr->loc, "E0603",
				"a borrowing field cannot hold a temporary; it would be freed at the end of the statement");
		return;
	}
	/* plain variable */
	coerce(cx, s->expr, t->ty, t->sym != NULL && t->sym->own, "the assigned value");
	if (t->sym != NULL && !t->sym->own && tlw0_type_is_pointer(t->ty) && s->expr->mode == TLW0_MODE_OWNED)
		tlw0_diag_error(D(cx), &s->expr->loc, "E0603",
			"`%s` borrows, so it cannot hold this temporary; declare it `var %s: own %s = ...`",
			t->name, t->name, tname(prog, t->ty));
}

static void
check_stmt(
	Ctx        *cx,
	Tlw0Stmt   *s
){
	Tlw0Program *prog;

	prog = cx->prog;
	switch (s->kind) {
	case TLW0_S_LET: {
		Tlw0Type *ty;
		gboolean own;

		if (s->type_expr != NULL) {
			ty = resolve_type(cx, s->type_expr);
			own = slot_own(s->type_expr, ty, FALSE);
			check_expr(cx, s->expr, ty, TRUE);
			/* unannotated ownership: an owned initializer makes an owning local */
			/* unannotated ownership: an owned initializer, or `none` (nothing
			 * to borrow yet), makes an owning local */
			if (s->type_expr->own == TLW0_OWN_DEFAULT && tlw0_type_is_pointer(ty) &&
			    (s->expr->mode == TLW0_MODE_OWNED || s->expr->mode == TLW0_MODE_LOCAL_OWN ||
			     s->expr->kind == TLW0_E_NONE))
				own = TRUE;
			coerce(cx, s->expr, ty, own, "the initializer");
			if (!own && tlw0_type_is_pointer(ty) && s->expr->mode == TLW0_MODE_OWNED)
				tlw0_diag_error(D(cx), &s->expr->loc, "E0603",
					"`%s` is declared `borrow` but its initializer is a temporary", s->name);
		} else {
			check_expr(cx, s->expr, NULL, TRUE);
			ty = s->expr->ty;
			own = tlw0_type_is_pointer(ty) &&
			      (s->expr->mode == TLW0_MODE_OWNED || s->expr->mode == TLW0_MODE_LOCAL_OWN);
			if (ty->kind == TLW0_T_NEVER)
				ty = prog->t_error;
		}
		if (ty->kind == TLW0_T_UNIT) {
			tlw0_diag_error(D(cx), &s->expr->loc, "E0419", "the initializer of `%s` has no value", s->name);
			ty = prog->t_error;
		}
		s->sym = declare_local(cx, s->name, ty, own, s->mutable_, TLW0_SYM_LOCAL);
		break;
	}
	case TLW0_S_ASSIGN:
		check_assign(cx, s);
		break;
	case TLW0_S_EXPR:
		check_expr(cx, s->expr, NULL, FALSE);
		break;
	case TLW0_S_IF:
		coerce(cx, s->expr, prog->t_bool, FALSE, "the condition");
		if (!is_error(s->expr->ty) && s->expr->ty->kind != TLW0_T_BOOL)
			tlw0_diag_error(D(cx), &s->expr->loc, "E0411", "the condition is not `bool`");
		push_scope(cx);
		check_block(cx, s->body);
		pop_scope(cx);
		if (s->else_ != NULL)
			check_stmt(cx, s->else_);
		break;
	case TLW0_S_WHILE:
		coerce(cx, s->expr, prog->t_bool, FALSE, "the loop condition");
		cx->loop_depth++;
		push_scope(cx);
		check_block(cx, s->body);
		pop_scope(cx);
		cx->loop_depth--;
		break;
	case TLW0_S_FOR: {
		Tlw0Type *it;

		push_scope(cx);
		if (s->range) {
			check_expr(cx, s->expr, NULL, TRUE);
			if (s->expr->kind == TLW0_E_INT) {
				check_expr(cx, s->expr2, NULL, TRUE);
				check_expr(cx, s->expr, s->expr2->ty, TRUE);
			} else {
				check_expr(cx, s->expr2, s->expr->ty, TRUE);
			}
			if (!is_error(s->expr->ty) && (!tlw0_type_is_int(s->expr->ty) ||
			    !tlw0_type_equal(s->expr->ty, s->expr2->ty)))
				tlw0_diag_error(D(cx), &s->loc, "E0401", "a range needs two integers of the same type");
			if (s->name2 != NULL)
				tlw0_diag_error(D(cx), &s->loc, "E0401", "a range loop takes one variable");
			s->iter_ty = s->expr->ty;
			s->sym = declare_local(cx, s->name, s->expr->ty, FALSE, FALSE, TLW0_SYM_LOCAL);
			s->sym->is_loop_var = TRUE;
		} else {
			check_expr(cx, s->expr, NULL, TRUE);
			it = s->expr->ty;
			s->iter_ty = it;
			if (is_error(it)) {
				s->sym = declare_local(cx, s->name, prog->t_error, FALSE, FALSE, TLW0_SYM_LOCAL);
				if (s->name2 != NULL)
					s->sym2 = declare_local(cx, s->name2, prog->t_error, FALSE, FALSE, TLW0_SYM_LOCAL);
			} else if (it->nullable) {
				tlw0_diag_error(D(cx), &s->expr->loc, "E0408", "iterating a value that may be `none`");
				s->sym = declare_local(cx, s->name, prog->t_error, FALSE, FALSE, TLW0_SYM_LOCAL);
			} else if (it->kind == TLW0_T_ARRAY) {
				if (s->name2 != NULL) {
					/* for i, x in xs: index and element */
					s->sym = declare_local(cx, s->name, prog->t_i64, FALSE, FALSE, TLW0_SYM_LOCAL);
					s->sym2 = declare_local(cx, s->name2, it->elem, FALSE, FALSE, TLW0_SYM_LOCAL);
				} else {
					s->sym = declare_local(cx, s->name, it->elem, FALSE, FALSE, TLW0_SYM_LOCAL);
				}
			} else if (it->kind == TLW0_T_MAP) {
				s->sym = declare_local(cx, s->name, it->key, FALSE, FALSE, TLW0_SYM_LOCAL);
				if (s->name2 != NULL)
					s->sym2 = declare_local(cx, s->name2, it->elem, FALSE, FALSE, TLW0_SYM_LOCAL);
			} else if (it->kind == TLW0_T_STR) {
				if (s->name2 != NULL) {
					s->sym = declare_local(cx, s->name, prog->t_i64, FALSE, FALSE, TLW0_SYM_LOCAL);
					s->sym2 = declare_local(cx, s->name2, prog->t_u8, FALSE, FALSE, TLW0_SYM_LOCAL);
				} else {
					s->sym = declare_local(cx, s->name, prog->t_u8, FALSE, FALSE, TLW0_SYM_LOCAL);
				}
			} else {
				tlw0_diag_error(D(cx), &s->expr->loc, "E0404", "cannot iterate a value of type `%s`",
					tname(prog, it));
				s->sym = declare_local(cx, s->name, prog->t_error, FALSE, FALSE, TLW0_SYM_LOCAL);
			}
			if (s->sym != NULL)
				s->sym->is_loop_var = TRUE;
			if (s->sym2 != NULL)
				s->sym2->is_loop_var = TRUE;
		}
		cx->loop_depth++;
		push_scope(cx);
		check_block(cx, s->body);
		pop_scope(cx);
		cx->loop_depth--;
		pop_scope(cx);
		break;
	}
	case TLW0_S_RETURN: {
		Tlw0Item *fn;

		fn = cx->fn;
		if (fn == NULL)
			break;
		if (s->expr == NULL) {
			if (fn->ret_ty->kind != TLW0_T_UNIT && !is_error(fn->ret_ty))
				tlw0_diag_error(D(cx), &s->loc, "E0401", "`%s` must return a `%s`",
					fn->name, tname(prog, fn->ret_ty));
			break;
		}
		if (fn->ret_ty->kind == TLW0_T_UNIT) {
			check_expr(cx, s->expr, NULL, TRUE);
			if (s->expr->ty->kind != TLW0_T_UNIT && s->expr->ty->kind != TLW0_T_NEVER && !is_error(s->expr->ty))
				tlw0_diag_error(D(cx), &s->expr->loc, "E0401",
					"`%s` returns nothing, but this is a `%s`", fn->name, tname(prog, s->expr->ty));
			break;
		}
		coerce(cx, s->expr, fn->ret_ty, fn->ret_own, "the return value");
		if (!fn->ret_own && tlw0_type_is_pointer(fn->ret_ty)) {
			if (s->expr->mode == TLW0_MODE_OWNED)
				tlw0_diag_error(D(cx), &s->expr->loc, "E0602",
					"`%s` returns a borrow but this value is a temporary; declare `-> own %s`",
					fn->name, tname(prog, fn->ret_ty));
			else if (s->expr->mode == TLW0_MODE_LOCAL_OWN)
				tlw0_diag_error(D(cx), &s->expr->loc, "E0602",
					"returning a borrow of a local that is freed on return; declare `-> own %s`",
					tname(prog, fn->ret_ty));
		}
		break;
	}
	case TLW0_S_BREAK:
	case TLW0_S_CONTINUE:
		if (cx->loop_depth == 0)
			tlw0_diag_error(D(cx), &s->loc, "E0412", "`%s` outside a loop",
				s->kind == TLW0_S_BREAK ? "break" : "continue");
		break;
	case TLW0_S_BLOCK:
		push_scope(cx);
		check_block(cx, s->body);
		pop_scope(cx);
		break;
	}
}

/* ---------------------------------------------------------------------------
 * Items
 * ------------------------------------------------------------------------- */

static void
check_fn(
	Ctx        *cx,
	Tlw0Item   *fn
){
	guint i;

	cx->fn = fn;
	cx->cnames = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	/* reserve names the emitter uses inside every function */
	g_hash_table_add(cx->cnames, g_strdup("error"));
	g_hash_table_add(cx->cnames, g_strdup("out_result"));
	push_scope(cx);
	for (i = 0; i < fn->params->len; i++) {
		Tlw0Param *prm;

		prm = g_ptr_array_index(fn->params, i);
		prm->sym = declare_local(cx, prm->name, prm->ty, prm->own, FALSE, TLW0_SYM_PARAM);
	}
	if (fn->body != NULL) {
		check_block(cx, fn->body);
		if (fn->ret_ty->kind != TLW0_T_UNIT && !is_error(fn->ret_ty) && !block_diverges(fn->body))
			tlw0_diag_error(D(cx), &fn->body->end_loc, "E0413",
				"`%s` must return a `%s` on every path", fn->name, tname(cx->prog, fn->ret_ty));
	}
	pop_scope(cx);
	g_hash_table_unref(cx->cnames);
	cx->cnames = NULL;
	cx->fn = NULL;
}

static void
check_main(
	Ctx        *cx,
	Tlw0Item   *fn
){
	Tlw0Program *prog;
	gboolean ok;

	prog = cx->prog;
	ok = TRUE;
	if (fn->params->len > 1)
		ok = FALSE;
	if (fn->params->len == 1) {
		Tlw0Param *prm;

		prm = g_ptr_array_index(fn->params, 0);
		if (prm->ty->kind != TLW0_T_ARRAY || prm->ty->elem->kind != TLW0_T_STR || prm->own)
			ok = FALSE;
	}
	if (fn->ret_ty->kind != TLW0_T_UNIT && fn->ret_ty->kind != TLW0_T_INT &&
	    fn->ret_ty->kind != TLW0_T_I64 && fn->ret_ty->kind != TLW0_T_I32)
		ok = FALSE;
	if (!ok)
		tlw0_diag_error(prog->diag, &fn->loc, "E0801",
			"`main` is `fn main()` or `fn main(args: [str])`, returning nothing or `int` (optionally `! GError`)");
}

static void
check_const(
	Ctx        *cx,
	Tlw0Item   *it
){
	Tlw0Type *ty;
	Tlw0ExprKind k;

	ty = it->const_type != NULL ? resolve_type(cx, it->const_type) : NULL;
	k = it->const_value->kind;
	if (k == TLW0_E_UNARY && it->const_value->a->kind == TLW0_E_FLOAT)
		k = TLW0_E_FLOAT;
	check_expr(cx, it->const_value, ty, TRUE);
	if (k != TLW0_E_INT && k != TLW0_E_FLOAT && k != TLW0_E_BOOL && k != TLW0_E_CHAR &&
	    !(k == TLW0_E_STRING && it->const_value->mode == TLW0_MODE_LITERAL)) {
		tlw0_diag_error(D(cx), &it->const_value->loc, "E0401",
			"a constant must be a literal (number, bool, character or plain string)");
	}
	it->ty = ty != NULL ? ty : it->const_value->ty;
}

gboolean
tlw0_program_check(
	Tlw0Program    *prog
){
	Ctx cx;
	guint i;

	memset(&cx, 0, sizeof(cx));
	cx.prog = prog;
	cx.item_syms = g_hash_table_new(g_direct_hash, g_direct_equal);
	cx.mod_syms = g_hash_table_new(g_direct_hash, g_direct_equal);
	cx.scopes = g_ptr_array_new_with_free_func(free_scope);

	/* the runtime claims some C names at file scope */
	g_hash_table_add(prog->c_globals, g_strdup("main"));

	for (i = 0; i < prog->modules->len; i++)
		name_module(prog, g_ptr_array_index(prog->modules, i));
	for (i = 0; i < prog->modules->len; i++) {
		cx.mod = g_ptr_array_index(prog->modules, i);
		declare_items(&cx, cx.mod);
	}
	for (i = 0; i < prog->modules->len; i++)
		declare_signatures(&cx, g_ptr_array_index(prog->modules, i));

	for (i = 0; i < prog->modules->len; i++) {
		Tlw0Module *m;
		guint j;

		m = g_ptr_array_index(prog->modules, i);
		cx.mod = m;
		for (j = 0; j < m->items->len; j++) {
			Tlw0Item *it;

			it = g_ptr_array_index(m->items, j);
			if (it->kind == TLW0_I_CONST)
				check_const(&cx, it);
		}
	}
	for (i = 0; i < prog->modules->len; i++) {
		Tlw0Module *m;
		guint j;

		m = g_ptr_array_index(prog->modules, i);
		cx.mod = m;
		for (j = 0; j < m->items->len; j++) {
			Tlw0Item *it;

			it = g_ptr_array_index(m->items, j);
			if (it->kind == TLW0_I_FN)
				check_fn(&cx, it);
		}
	}
	if (prog->main_fn != NULL)
		check_main(&cx, prog->main_fn);

	g_hash_table_unref(cx.item_syms);
	g_hash_table_unref(cx.mod_syms);
	g_ptr_array_unref(cx.scopes);
	(void)module_symbol;
	return prog->diag->errors == 0;
}
