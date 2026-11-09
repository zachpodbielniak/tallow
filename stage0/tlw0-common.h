/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw0-common.h - shared plumbing for tallow0: the allocation arena,
 * source locations and diagnostics.
 *
 * tallow0 is the stage-0 bootstrap compiler: a small, hand-written C
 * compiler for the Tallow subset whose only job is to compile tallowc.
 * Every AST node, type and string it creates lives in one arena that is
 * released when compilation ends, so the passes never free individual
 * nodes.
 */

#ifndef TLW0_COMMON_H
#define TLW0_COMMON_H

#include <glib.h>

G_BEGIN_DECLS

/* ---------------------------------------------------------------------------
 * Arena
 * ------------------------------------------------------------------------- */

typedef struct _Tlw0Arena Tlw0Arena;

/**
 * tlw0_arena_new:
 *
 * Returns: (transfer full): an empty arena
 */
Tlw0Arena *
tlw0_arena_new(
	void
);

/**
 * tlw0_arena_free:
 * @arena: (transfer full) (nullable): an arena
 *
 * Frees the arena and every block allocated from it.
 */
void
tlw0_arena_free(
	Tlw0Arena  *arena
);

/**
 * tlw0_arena_alloc:
 * @arena: an arena
 * @size: bytes to allocate
 *
 * Returns: (transfer none): zero-filled memory owned by @arena
 */
gpointer
tlw0_arena_alloc(
	Tlw0Arena  *arena,
	gsize       size
);

/**
 * tlw0_arena_strdup:
 * @arena: an arena
 * @s: (nullable): string to copy
 *
 * Returns: (transfer none) (nullable): a copy owned by @arena
 */
gchar *
tlw0_arena_strdup(
	Tlw0Arena      *arena,
	const gchar    *s
);

/**
 * tlw0_arena_strndup:
 * @arena: an arena
 * @s: bytes to copy
 * @n: number of bytes
 *
 * Returns: (transfer none): a NUL-terminated copy owned by @arena
 */
gchar *
tlw0_arena_strndup(
	Tlw0Arena      *arena,
	const gchar    *s,
	gsize           n
);

/**
 * tlw0_arena_take:
 * @arena: an arena
 * @s: (transfer full): a g_malloc'd string
 *
 * Hands @s to the arena so it is freed with it.
 *
 * Returns: (transfer none): @s
 */
gchar *
tlw0_arena_take(
	Tlw0Arena  *arena,
	gchar      *s
);

/**
 * tlw0_arena_ptr_array:
 * @arena: an arena
 *
 * Returns: (transfer none): a new #GPtrArray freed with @arena; it does
 *   not own its elements
 */
GPtrArray *
tlw0_arena_ptr_array(
	Tlw0Arena  *arena
);

#define TLW0_NEW(arena, Type) ((Type *)tlw0_arena_alloc((arena), sizeof(Type)))

/* ---------------------------------------------------------------------------
 * Source files and locations
 * ------------------------------------------------------------------------- */

/**
 * Tlw0Source:
 * @path: path as given or resolved
 * @text: full contents, NUL-terminated
 * @len: length of @text in bytes
 *
 * One loaded `.tlw` file.
 */
typedef struct
{
	gchar  *path;
	gchar  *text;
	gsize   len;
} Tlw0Source;

/**
 * Tlw0Loc:
 * @src: the file
 * @line: 1-based line
 * @col: 1-based column (bytes)
 * @offset: byte offset in the file
 */
typedef struct
{
	Tlw0Source *src;
	gint        line;
	gint        col;
	gsize       offset;
} Tlw0Loc;

/* ---------------------------------------------------------------------------
 * Diagnostics
 * ------------------------------------------------------------------------- */

/**
 * Tlw0Diag:
 *
 * Collects errors. Every error has a stable code (E0101 ...) listed in
 * docs/reference/diagnostics.org; the test suite checks the two agree.
 */
typedef struct
{
	GString    *out;
	guint       errors;
	guint       limit;
} Tlw0Diag;

/**
 * Tlw0DiagCode:
 *
 * Stable diagnostic codes. The numeric hundreds digit names the pass:
 * 1 lexer, 2 parser, 3 names, 4 types, 5 match, 6 ownership, 7 inline,
 * 8 program/driver.
 */
typedef struct
{
	const gchar *code;
	const gchar *title;
} Tlw0DiagCode;

/**
 * tlw0_diag_codes:
 * @out_n: (out): number of entries
 *
 * Returns: (transfer none) (array length=out_n): the code table
 */
const Tlw0DiagCode *
tlw0_diag_codes(
	guint      *out_n
);

void
tlw0_diag_init(
	Tlw0Diag   *diag
);

void
tlw0_diag_clear(
	Tlw0Diag   *diag
);

/**
 * tlw0_diag_error:
 * @diag: the collector
 * @loc: where; a %NULL @loc->src means "no location"
 * @code: stable code such as "E0401"
 * @fmt: printf-style message
 *
 * Records an error rendered as
 * `path:line:col: error[CODE]: message`, followed by the source line and
 * a caret under the column.
 */
void
tlw0_diag_error(
	Tlw0Diag       *diag,
	const Tlw0Loc  *loc,
	const gchar    *code,
	const gchar    *fmt,
	...
) G_GNUC_PRINTF(4, 5);

/**
 * tlw0_diag_note:
 * @diag: the collector
 * @loc: (nullable): where
 * @fmt: printf-style message
 *
 * Appends a `note:` line attached to the previous error.
 */
void
tlw0_diag_note(
	Tlw0Diag       *diag,
	const Tlw0Loc  *loc,
	const gchar    *fmt,
	...
) G_GNUC_PRINTF(3, 4);

/* ---------------------------------------------------------------------------
 * Small helpers
 * ------------------------------------------------------------------------- */

/**
 * tlw0_snake_case:
 * @name: a PascalCase or camelCase identifier
 *
 * "TokenKind" -> "token_kind", "HTTPServer" -> "http_server".
 *
 * Returns: (transfer full): the snake_case form
 */
gchar *
tlw0_snake_case(
	const gchar    *name
);

/**
 * tlw0_pascal_case:
 * @name: a snake_case or dotted identifier
 *
 * "tallowc.lexer" -> "TallowcLexer", "my_mod" -> "MyMod".
 *
 * Returns: (transfer full): the PascalCase form
 */
gchar *
tlw0_pascal_case(
	const gchar    *name
);

/**
 * tlw0_is_c_reserved:
 * @name: an identifier
 *
 * Returns: %TRUE when @name may not be used verbatim as a C identifier in
 *   generated code (C keywords, common libc names, GLib/runtime prefixes)
 */
gboolean
tlw0_is_c_reserved(
	const gchar    *name
);

G_END_DECLS

#endif /* TLW0_COMMON_H */
