/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw0-parser.h - recursive-descent parser (Pratt for expressions) for
 * the Tallow subset.
 */

#ifndef TLW0_PARSER_H
#define TLW0_PARSER_H

#include "tlw0-ast.h"
#include "tlw0-lexer.h"

G_BEGIN_DECLS

/**
 * tlw0_parse_module:
 * @arena: arena owning the tree
 * @src: the file
 * @diag: error sink
 *
 * Tokenizes and parses one file. Errors are reported to @diag; the
 * parser recovers at item boundaries so one mistake does not hide the
 * rest of the file.
 *
 * Returns: (transfer none): the module, owned by @arena
 */
Tlw0Module *
tlw0_parse_module(
	Tlw0Arena      *arena,
	Tlw0Source     *src,
	Tlw0Diag       *diag
);

/**
 * tlw0_decode_escapes:
 * @arena: arena for the result
 * @raw: literal text between quotes, no interpolations
 * @loc: location for diagnostics
 * @diag: error sink
 *
 * Returns: (transfer none): the decoded bytes
 */
gchar *
tlw0_decode_escapes(
	Tlw0Arena      *arena,
	const gchar    *raw,
	gsize           len,
	const Tlw0Loc  *loc,
	Tlw0Diag       *diag
);

G_END_DECLS

#endif /* TLW0_PARSER_H */
