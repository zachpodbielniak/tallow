/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw0-ast.h - the syntax tree for the Tallow subset accepted by tallow0.
 *
 * Every node is a plain tagged struct allocated in the compilation arena.
 * The checker annotates expression nodes in place (type, ownership mode,
 * resolved symbol) and the emitter reads those annotations; nothing is
 * rebuilt between passes.
 */

#ifndef TLW0_AST_H
#define TLW0_AST_H

#include "tlw0-common.h"

G_BEGIN_DECLS

typedef struct _Tlw0TypeExpr  Tlw0TypeExpr;
typedef struct _Tlw0Expr      Tlw0Expr;
typedef struct _Tlw0Stmt      Tlw0Stmt;
typedef struct _Tlw0Block     Tlw0Block;
typedef struct _Tlw0Pattern   Tlw0Pattern;
typedef struct _Tlw0Item      Tlw0Item;
typedef struct _Tlw0Module    Tlw0Module;
typedef struct _Tlw0Type      Tlw0Type;
typedef struct _Tlw0Symbol    Tlw0Symbol;

/* ---------------------------------------------------------------------------
 * Syntactic types
 * ------------------------------------------------------------------------- */

typedef enum
{
	TLW0_OWN_DEFAULT,   /* nothing written: context decides */
	TLW0_OWN_OWN,       /* own T */
	TLW0_OWN_BORROW     /* borrow T */
} Tlw0Ownership;

typedef enum
{
	TLW0_TE_NAMED,      /* i64, str, Token, ast.Expr */
	TLW0_TE_ARRAY,      /* [T] */
	TLW0_TE_MAP,        /* {K: V} */
	TLW0_TE_UNIT        /* () */
} Tlw0TypeExprKind;

struct _Tlw0TypeExpr
{
	Tlw0TypeExprKind kind;
	Tlw0Loc          loc;
	Tlw0Ownership    own;
	gboolean         nullable;   /* ?T */
	gchar           *name;       /* NAMED: possibly dotted */
	Tlw0TypeExpr    *elem;       /* ARRAY elem, MAP value */
	Tlw0TypeExpr    *key;        /* MAP key */
};

/* ---------------------------------------------------------------------------
 * Expressions
 * ------------------------------------------------------------------------- */

typedef enum
{
	TLW0_E_INT,
	TLW0_E_FLOAT,
	TLW0_E_STRING,      /* parts: literal text and interpolations */
	TLW0_E_CHAR,
	TLW0_E_BOOL,
	TLW0_E_NONE,
	TLW0_E_SOME,
	TLW0_E_IDENT,
	TLW0_E_FIELD,       /* a.b (also module and type qualification) */
	TLW0_E_CALL,
	TLW0_E_INDEX,       /* a[i] */
	TLW0_E_SLICE,       /* a[i..j], a[i..] */
	TLW0_E_UNARY,
	TLW0_E_BINARY,
	TLW0_E_CAST,        /* e as T */
	TLW0_E_TRY,         /* e? */
	TLW0_E_COALESCE,    /* a ?? b */
	TLW0_E_CONSTRUCT,   /* Name { f = e, ... } */
	TLW0_E_ARRAY,       /* [a, b] */
	TLW0_E_MAP,         /* {k: v} */
	TLW0_E_MATCH,
	TLW0_E_IS,          /* e is Variant */
	TLW0_E_INLINE,      /* inline c (x) -> T { ... } */
	TLW0_E_BLOCK        /* { stmts; value } as a match-arm value */
} Tlw0ExprKind;

typedef enum
{
	TLW0_OP_ADD, TLW0_OP_SUB, TLW0_OP_MUL, TLW0_OP_DIV, TLW0_OP_MOD,
	TLW0_OP_EQ, TLW0_OP_NE, TLW0_OP_LT, TLW0_OP_LE, TLW0_OP_GT, TLW0_OP_GE,
	TLW0_OP_AND, TLW0_OP_OR,
	TLW0_OP_BITAND, TLW0_OP_BITOR, TLW0_OP_BITXOR, TLW0_OP_SHL, TLW0_OP_SHR,
	TLW0_OP_NEG, TLW0_OP_NOT, TLW0_OP_BITNOT
} Tlw0Op;

/*
 * Tlw0Mode:
 * How an expression's value is held, which decides moves and temporaries.
 * Scalars are always TLW0_MODE_VALUE.
 */
typedef enum
{
	TLW0_MODE_VALUE,     /* scalar or unit */
	TLW0_MODE_BORROWED,  /* a reference someone else owns */
	TLW0_MODE_OWNED,     /* a fresh owned value with no home yet */
	TLW0_MODE_LOCAL_OWN, /* an own local that can be moved or borrowed */
	TLW0_MODE_LITERAL    /* a string literal: borrowed, dup'd on demand */
} Tlw0Mode;

typedef struct
{
	gchar      *text;   /* literal part (decoded), or NULL */
	Tlw0Expr   *expr;   /* interpolated expression, or NULL */
	gchar      *spec;   /* format spec after ':', or NULL */
	Tlw0Loc     loc;
} Tlw0StrPart;

typedef struct
{
	gchar      *name;
	Tlw0Expr   *value;
	Tlw0Loc     loc;
} Tlw0FieldInit;

typedef struct _Tlw0MatchArm
{
	Tlw0Pattern *pat;
	Tlw0Expr    *guard;     /* nullable */
	Tlw0Expr    *body;      /* expression, or a BLOCK expression */
	Tlw0Loc      loc;
} Tlw0MatchArm;

struct _Tlw0Expr
{
	Tlw0ExprKind kind;
	Tlw0Loc      loc;

	/* literals */
	gint64       ival;
	guint64      uval;
	gboolean     is_unsigned_lit;
	gdouble      fval;
	gboolean     bval;
	GPtrArray   *parts;      /* STRING: Tlw0StrPart* */

	/* names */
	gchar       *name;       /* IDENT name, FIELD member, IS variant, CONSTRUCT type */

	/* children */
	Tlw0Expr    *a;          /* operand / callee / object / scrutinee */
	Tlw0Expr    *b;          /* rhs / index / slice start */
	Tlw0Expr    *c;          /* slice end (nullable) */
	GPtrArray   *args;       /* CALL args, ARRAY elems: Tlw0Expr* */
	GPtrArray   *keys;       /* MAP keys: Tlw0Expr* (values in args) */
	GPtrArray   *fields;     /* CONSTRUCT: Tlw0FieldInit* */
	GPtrArray   *arms;       /* MATCH: Tlw0MatchArm* */
	Tlw0Op       op;
	Tlw0TypeExpr *type_expr; /* CAST target, INLINE result */
	Tlw0Block   *block;      /* BLOCK */
	Tlw0Expr    *value;      /* BLOCK trailing value (nullable) */

	/* INLINE */
	gchar       *lang;
	GPtrArray   *bind_names; /* gchar* */
	gchar       *raw;
	Tlw0Loc      raw_loc;

	/* checker annotations */
	Tlw0Type    *ty;
	gboolean     ty_own;     /* for pointer types: the value is owned */
	Tlw0Mode     mode;
	Tlw0Symbol  *sym;        /* resolved IDENT / FIELD-as-qualified-name */
	Tlw0Item    *callee_item;/* resolved function for CALL / method */
	gboolean     is_method;  /* CALL: a.m(...) rewritten to m(a, ...) */
	gint         builtin;    /* CALL: builtin method / function id */
	Tlw0Item    *variant_of; /* CONSTRUCT/IS: the sum type item */
	gint         variant_idx;
	gboolean     try_target; /* CALL used under ? or ok/err match */
	gboolean     cast_unsigned;
	gboolean     fallible_call; /* CALL: callee is fallible */
	Tlw0Type    *elem_hint;  /* ARRAY/MAP/NONE literal: expected type */
	gboolean     hint_own;   /* elem_hint: owned slot */
};

/* ---------------------------------------------------------------------------
 * Patterns
 * ------------------------------------------------------------------------- */

typedef enum
{
	TLW0_P_WILD,
	TLW0_P_BIND,
	TLW0_P_INT,
	TLW0_P_STRING,
	TLW0_P_CHAR,
	TLW0_P_BOOL,
	TLW0_P_VARIANT,     /* Name, Name { f, f = p, .. }, Type.Name */
	TLW0_P_SOME,
	TLW0_P_NONE,
	TLW0_P_OK,
	TLW0_P_ERR
} Tlw0PatKind;

typedef struct
{
	gchar       *name;
	Tlw0Pattern *pat;    /* NULL: bind a variable called @name */
	Tlw0Loc      loc;
} Tlw0FieldPat;

struct _Tlw0Pattern
{
	Tlw0PatKind  kind;
	Tlw0Loc      loc;
	gchar       *name;   /* BIND name, VARIANT name (possibly Type.Name) */
	gint64       ival;
	gchar       *sval;
	gboolean     bval;
	GPtrArray   *fields; /* VARIANT: Tlw0FieldPat* */
	Tlw0Pattern *sub;    /* SOME / OK / ERR */

	/* checker annotations */
	Tlw0Item    *variant_of;
	gint         variant_idx;
	Tlw0Symbol  *sym;    /* BIND */
};

/* ---------------------------------------------------------------------------
 * Statements and blocks
 * ------------------------------------------------------------------------- */

typedef enum
{
	TLW0_S_LET,
	TLW0_S_ASSIGN,
	TLW0_S_EXPR,
	TLW0_S_IF,
	TLW0_S_WHILE,
	TLW0_S_FOR,         /* for x in xs / for k, v in m / for i in a..b */
	TLW0_S_RETURN,
	TLW0_S_BREAK,
	TLW0_S_CONTINUE,
	TLW0_S_BLOCK
} Tlw0StmtKind;

struct _Tlw0Stmt
{
	Tlw0StmtKind kind;
	Tlw0Loc      loc;
	gchar       *name;       /* LET name, FOR first var */
	gchar       *name2;      /* FOR second var */
	gboolean     mutable_;   /* LET: var */
	Tlw0TypeExpr *type_expr; /* LET annotation */
	Tlw0Expr    *expr;       /* LET init, ASSIGN value, EXPR, IF/WHILE cond, FOR iterable/lo, RETURN */
	Tlw0Expr    *expr2;      /* FOR hi (range), ASSIGN target */
	Tlw0Op       op;         /* ASSIGN compound op */
	gboolean     compound;
	Tlw0Block   *body;       /* IF then, WHILE/FOR body, BLOCK */
	Tlw0Stmt    *else_;      /* IF else: an IF or a BLOCK stmt */
	gboolean     range;      /* FOR over a..b */

	/* checker annotations */
	Tlw0Symbol  *sym;
	Tlw0Symbol  *sym2;
	Tlw0Type    *iter_ty;
};

struct _Tlw0Block
{
	GPtrArray   *stmts;  /* Tlw0Stmt* */
	Tlw0Loc      loc;
	Tlw0Loc      end_loc;
};

/* ---------------------------------------------------------------------------
 * Items
 * ------------------------------------------------------------------------- */

typedef enum
{
	TLW0_I_FN,
	TLW0_I_STRUCT,
	TLW0_I_SUM,
	TLW0_I_EXTERN_FN,
	TLW0_I_EXTERN_TYPE,
	TLW0_I_CONST,
	TLW0_I_INCLUDE      /* extern include "header.h" */
} Tlw0ItemKind;

typedef struct
{
	gchar        *name;
	Tlw0TypeExpr *type_expr;
	Tlw0Loc       loc;
	Tlw0Type     *ty;
	gboolean      own;
} Tlw0Field;

typedef struct
{
	gchar       *name;
	GPtrArray   *fields;  /* Tlw0Field* (empty for payload-free) */
	Tlw0Loc      loc;
} Tlw0Variant;

typedef struct
{
	gchar        *name;
	Tlw0TypeExpr *type_expr;
	Tlw0Loc       loc;
	Tlw0Type     *ty;
	gboolean      own;
	Tlw0Symbol   *sym;
} Tlw0Param;

struct _Tlw0Item
{
	Tlw0ItemKind kind;
	Tlw0Loc      loc;
	gchar       *name;
	Tlw0Module  *module;

	/* FN / EXTERN_FN */
	GPtrArray    *params;     /* Tlw0Param* */
	Tlw0TypeExpr *ret;        /* NULL: unit */
	gboolean      fallible;   /* ! GError */
	Tlw0Block    *body;       /* FN */
	gchar        *cname;      /* EXTERN_*: C symbol / C type */
	gchar        *free_fn;    /* EXTERN_TYPE: C free function */
	gboolean      from_sig;   /* FN defined with a :: signature */

	/* STRUCT */
	GPtrArray    *fields;     /* Tlw0Field* */
	/* SUM */
	GPtrArray    *variants;   /* Tlw0Variant* */
	gboolean      is_enum;    /* every variant payload-free */

	/* CONST */
	Tlw0TypeExpr *const_type;
	Tlw0Expr     *const_value;

	/* checker annotations */
	Tlw0Type     *ty;         /* STRUCT/SUM/EXTERN_TYPE: the nominal type */
	Tlw0Type     *ret_ty;
	gboolean      ret_own;
	gchar        *c_name;     /* mangled C name (function or type) */
	gchar        *c_snake;    /* STRUCT/SUM: snake prefix for helpers */
	gchar        *c_upper;    /* SUM: tag prefix */
	gboolean      used;
};

struct _Tlw0Module
{
	gchar       *name;       /* dotted, NULL for the root without `module` */
	gchar       *c_prefix;   /* snake prefix ("" for root) */
	gchar       *c_type_prefix; /* Pascal prefix */
	Tlw0Source  *src;
	GPtrArray   *imports;    /* Tlw0Import* */
	GPtrArray   *items;      /* Tlw0Item* */
	GHashTable  *names;      /* name -> Tlw0Item* (owned by arena tables) */
	Tlw0Loc      loc;
	gboolean     is_prelude;
	GPtrArray   *includes;   /* extern include "x.h": gchar* */
};

typedef struct
{
	gchar       *path;       /* dotted module path */
	gchar       *alias;      /* `as X`, NULL for unqualified import */
	Tlw0Loc      loc;
	Tlw0Module  *module;
} Tlw0Import;

/* ---------------------------------------------------------------------------
 * Constructors
 * ------------------------------------------------------------------------- */

Tlw0Expr    *tlw0_expr_new(Tlw0Arena *arena, Tlw0ExprKind kind, const Tlw0Loc *loc);
Tlw0Stmt    *tlw0_stmt_new(Tlw0Arena *arena, Tlw0StmtKind kind, const Tlw0Loc *loc);
Tlw0Pattern *tlw0_pattern_new(Tlw0Arena *arena, Tlw0PatKind kind, const Tlw0Loc *loc);
Tlw0Item    *tlw0_item_new(Tlw0Arena *arena, Tlw0ItemKind kind, const Tlw0Loc *loc);
Tlw0TypeExpr *tlw0_type_expr_new(Tlw0Arena *arena, Tlw0TypeExprKind kind, const Tlw0Loc *loc);

G_END_DECLS

#endif /* TLW0_AST_H */
