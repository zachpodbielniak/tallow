/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw0-check.h - program loading, name resolution and type checking for
 * tallow0.
 *
 * A Tlw0Program is the whole program: the root module, every module it
 * imports (found on the search path) and the implicit prelude. The
 * checker resolves names, computes types and ownership modes, checks
 * match exhaustiveness and missing returns, and leaves annotations on the
 * tree for the emitter.
 */

#ifndef TLW0_CHECK_H
#define TLW0_CHECK_H

#include "tlw0-ast.h"

G_BEGIN_DECLS

typedef enum
{
	TLW0_T_ERROR,
	TLW0_T_UNIT,
	TLW0_T_NEVER,
	TLW0_T_BOOL,
	TLW0_T_I8,
	TLW0_T_I16,
	TLW0_T_I32,
	TLW0_T_I64,
	TLW0_T_U8,
	TLW0_T_U16,
	TLW0_T_U32,
	TLW0_T_U64,
	TLW0_T_INT,
	TLW0_T_F32,
	TLW0_T_F64,
	TLW0_T_STR,
	TLW0_T_ARRAY,
	TLW0_T_MAP,
	TLW0_T_STRUCT,
	TLW0_T_SUM,
	TLW0_T_ENUM,
	TLW0_T_EXTERN,
	TLW0_T_GERROR
} Tlw0TypeKind;

/**
 * Tlw0Type:
 * @kind: what it is
 * @nullable: `?T`
 * @elem: ARRAY element, MAP value
 * @key: MAP key
 * @elem_own: the container owns its elements / values
 * @item: STRUCT/SUM/ENUM/EXTERN declaration
 *
 * A semantic type. Ownership of a *slot* (local, parameter, field,
 * return) is tracked beside the type, not inside it; only containers
 * record whether they own their elements.
 */
struct _Tlw0Type
{
	Tlw0TypeKind kind;
	gboolean     nullable;
	Tlw0Type    *elem;
	Tlw0Type    *key;
	gboolean     elem_own;
	Tlw0Item    *item;
};

typedef enum
{
	TLW0_SYM_LOCAL,
	TLW0_SYM_PARAM,
	TLW0_SYM_ITEM,
	TLW0_SYM_MODULE
} Tlw0SymKind;

/**
 * Tlw0Symbol:
 *
 * A resolved name. Locals and parameters carry their C name, which is
 * unique inside the generated function.
 */
struct _Tlw0Symbol
{
	Tlw0SymKind  kind;
	gchar       *name;
	Tlw0Type    *ty;
	gboolean     own;        /* pointer local/param owns its value */
	gboolean     mutable_;
	gchar       *c_name;
	Tlw0Item    *item;       /* SYM_ITEM */
	Tlw0Module  *module;     /* SYM_MODULE */
	gboolean     used;
	gboolean     is_match_binding;
	gboolean     is_loop_var;
};

/* builtin call / method ids stored in Tlw0Expr.builtin */
typedef enum
{
	TLW0_B_NONE = 0,
	TLW0_B_PANIC,
	TLW0_B_EXIT,
	TLW0_B_ASSERT,
	TLW0_B_FAIL,
	TLW0_B_ARRAY_LEN,
	TLW0_B_ARRAY_PUSH,
	TLW0_B_ARRAY_POP,
	TLW0_B_ARRAY_LAST,
	TLW0_B_ARRAY_INSERT,
	TLW0_B_ARRAY_REMOVE,
	TLW0_B_ARRAY_CLEAR,
	TLW0_B_ARRAY_SORT,
	TLW0_B_ARRAY_JOIN,
	TLW0_B_ARRAY_IS_EMPTY,
	TLW0_B_MAP_LEN,
	TLW0_B_MAP_HAS,
	TLW0_B_MAP_REMOVE,
	TLW0_B_MAP_KEYS,
	TLW0_B_OPT_UNWRAP,
	TLW0_B_OPT_IS_SOME,
	TLW0_B_OPT_IS_NONE,
	TLW0_B_STR_LEN,
	TLW0_B_DUP
} Tlw0Builtin;

/**
 * Tlw0Program:
 *
 * Everything the checker and emitter need about one compilation.
 */
typedef struct
{
	Tlw0Arena   *arena;
	Tlw0Diag    *diag;
	GPtrArray   *search;     /* gchar* directories */
	GPtrArray   *modules;    /* Tlw0Module*, root first, prelude last */
	GHashTable  *by_name;    /* dotted name -> Tlw0Module* */
	Tlw0Module  *root;
	Tlw0Module  *prelude;
	Tlw0Item    *main_fn;    /* root `main`, or NULL for a library */
	GHashTable  *c_globals;  /* C names taken at file scope */
	GPtrArray   *opt_enums;  /* enum items needing an Opt struct */

	/* prebuilt types */
	Tlw0Type    *t_error;
	Tlw0Type    *t_unit;
	Tlw0Type    *t_never;
	Tlw0Type    *t_bool;
	Tlw0Type    *t_i64;
	Tlw0Type    *t_u8;
	Tlw0Type    *t_int;
	Tlw0Type    *t_f64;
	Tlw0Type    *t_str;
	Tlw0Type    *t_gerror;
} Tlw0Program;

/**
 * tlw0_program_new:
 * @arena: arena for every allocation
 * @diag: error sink
 *
 * Returns: (transfer full): an empty program; free with
 *   tlw0_program_free()
 */
Tlw0Program *
tlw0_program_new(
	Tlw0Arena  *arena,
	Tlw0Diag   *diag
);

void
tlw0_program_free(
	Tlw0Program    *prog
);

/**
 * tlw0_program_add_search_dir:
 * @prog: the program
 * @dir: a directory searched for imported modules (`a.b` -> `a/b.tlw`)
 */
void
tlw0_program_add_search_dir(
	Tlw0Program    *prog,
	const gchar    *dir
);

/**
 * tlw0_program_load:
 * @prog: the program
 * @path: the root `.tlw` file
 * @use_prelude: load `tallow/prelude.tlw` from the search path
 *
 * Parses @path, then every module it imports, transitively.
 *
 * Returns: %FALSE when a file could not be read or parsed
 */
gboolean
tlw0_program_load(
	Tlw0Program    *prog,
	const gchar    *path,
	gboolean        use_prelude
);

/**
 * tlw0_program_check:
 * @prog: a loaded program
 *
 * Resolves names and type-checks every module.
 *
 * Returns: %TRUE when no errors were reported
 */
gboolean
tlw0_program_check(
	Tlw0Program    *prog
);

/* type helpers shared with the emitter */
gboolean     tlw0_type_is_pointer(const Tlw0Type *t);
gboolean     tlw0_type_is_int(const Tlw0Type *t);
gboolean     tlw0_type_is_float(const Tlw0Type *t);
gboolean     tlw0_type_is_scalar(const Tlw0Type *t);
gboolean     tlw0_type_equal(const Tlw0Type *a, const Tlw0Type *b);
gchar       *tlw0_type_name(const Tlw0Type *t);
Tlw0Type    *tlw0_type_strip_null(Tlw0Program *prog, Tlw0Type *t);
Tlw0Type    *tlw0_type_with_null(Tlw0Program *prog, Tlw0Type *t);

G_END_DECLS

#endif /* TLW0_CHECK_H */
