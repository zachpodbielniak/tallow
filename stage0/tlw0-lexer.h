/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw0-lexer.h - tokens and the tokenizer for tallow0.
 *
 * The whole file is tokenized up front into an array the parser walks
 * with arbitrary lookahead. String literals keep their raw text (between
 * the quotes); the parser splits `${...}` interpolations out of them and
 * re-lexes each embedded expression at its real offset so diagnostics
 * point into the original file.
 */

#ifndef TLW0_LEXER_H
#define TLW0_LEXER_H

#include "tlw0-common.h"

G_BEGIN_DECLS

typedef enum
{
	TLW0_TOK_EOF,
	TLW0_TOK_IDENT,
	TLW0_TOK_INT,
	TLW0_TOK_FLOAT,
	TLW0_TOK_STRING,       /* "...", raw text with escapes and ${} intact */
	TLW0_TOK_HEREDOC,      /* """...""" (rejected by tallow0, subset rule) */
	TLW0_TOK_CHAR,         /* 'a' */
	TLW0_TOK_RAW_BLOCK,    /* body of an inline block, braces excluded */

	/* keywords */
	TLW0_TOK_KW_MODULE,
	TLW0_TOK_KW_IMPORT,
	TLW0_TOK_KW_AS,
	TLW0_TOK_KW_EXTERN,
	TLW0_TOK_KW_FN,
	TLW0_TOK_KW_TYPE,
	TLW0_TOK_KW_STRUCT,
	TLW0_TOK_KW_LET,
	TLW0_TOK_KW_VAR,
	TLW0_TOK_KW_RETURN,
	TLW0_TOK_KW_IF,
	TLW0_TOK_KW_ELSE,
	TLW0_TOK_KW_MATCH,
	TLW0_TOK_KW_WHILE,
	TLW0_TOK_KW_FOR,
	TLW0_TOK_KW_IN,
	TLW0_TOK_KW_BREAK,
	TLW0_TOK_KW_CONTINUE,
	TLW0_TOK_KW_TRUE,
	TLW0_TOK_KW_FALSE,
	TLW0_TOK_KW_NONE,
	TLW0_TOK_KW_SOME,
	TLW0_TOK_KW_OK,
	TLW0_TOK_KW_ERR,
	TLW0_TOK_KW_OWN,
	TLW0_TOK_KW_BORROW,
	TLW0_TOK_KW_MOVE,
	TLW0_TOK_KW_INLINE,
	TLW0_TOK_KW_IS,
	TLW0_TOK_KW_FREE,
	TLW0_TOK_KW_PREFIX,
	TLW0_TOK_KW_WHERE,
	TLW0_TOK_KW_PURE,
	TLW0_TOK_KW_ASYNC,
	TLW0_TOK_KW_AWAIT,
	TLW0_TOK_KW_IFACE,
	TLW0_TOK_KW_IMPL,
	TLW0_TOK_KW_TEST,
	TLW0_TOK_KW_WEAK,

	/* punctuation */
	TLW0_TOK_LPAREN,
	TLW0_TOK_RPAREN,
	TLW0_TOK_LBRACE,
	TLW0_TOK_RBRACE,
	TLW0_TOK_LBRACKET,
	TLW0_TOK_RBRACKET,
	TLW0_TOK_COMMA,
	TLW0_TOK_SEMI,
	TLW0_TOK_COLON,
	TLW0_TOK_COLONCOLON,
	TLW0_TOK_DOT,
	TLW0_TOK_DOTDOT,
	TLW0_TOK_ARROW,        /* -> */
	TLW0_TOK_FATARROW,     /* => */
	TLW0_TOK_QUESTION,     /* ? */
	TLW0_TOK_QQ,           /* ?? */
	TLW0_TOK_BANG,         /* ! */
	TLW0_TOK_ASSIGN,       /* = */
	TLW0_TOK_PLUSEQ,
	TLW0_TOK_MINUSEQ,
	TLW0_TOK_STAREQ,
	TLW0_TOK_SLASHEQ,
	TLW0_TOK_PERCENTEQ,
	TLW0_TOK_EQ,           /* == */
	TLW0_TOK_NE,
	TLW0_TOK_LT,
	TLW0_TOK_LE,
	TLW0_TOK_GT,
	TLW0_TOK_GE,
	TLW0_TOK_PLUS,
	TLW0_TOK_MINUS,
	TLW0_TOK_STAR,
	TLW0_TOK_SLASH,
	TLW0_TOK_PERCENT,
	TLW0_TOK_AMPAMP,
	TLW0_TOK_PIPEPIPE,
	TLW0_TOK_AMP,
	TLW0_TOK_PIPE,
	TLW0_TOK_CARET,
	TLW0_TOK_TILDE,
	TLW0_TOK_SHL,
	TLW0_TOK_SHR,
	TLW0_TOK_PIPEGT,       /* |> */
	TLW0_TOK_BACKSLASH,    /* \ (lambda) */
	TLW0_TOK_AT,           /* @ (attribute) */
	TLW0_TOK_DOLLARPAREN,  /* $( (command) */
	TLW0_TOK_UNDERSCORE,   /* _ */

	TLW0_TOK_COUNT
} Tlw0TokKind;

/**
 * Tlw0Token:
 * @kind: what it is
 * @loc: where it starts
 * @text: (nullable): identifier name, raw literal text or raw block
 * @len: byte length of the token in the source
 */
typedef struct
{
	Tlw0TokKind  kind;
	Tlw0Loc      loc;
	gchar       *text;
	gsize        len;
} Tlw0Token;

/**
 * tlw0_lex:
 * @arena: arena owning the tokens and their text
 * @src: file to tokenize
 * @base: location of @src->text[@start] (used when re-lexing an
 *   interpolated expression inside a string)
 * @start: first byte to lex
 * @end: one past the last byte to lex
 * @diag: error sink
 *
 * Returns: (transfer none): a #GPtrArray of #Tlw0Token ending in
 *   %TLW0_TOK_EOF; owned by @arena
 */
GPtrArray *
tlw0_lex(
	Tlw0Arena      *arena,
	Tlw0Source     *src,
	const Tlw0Loc  *base,
	gsize           start,
	gsize           end,
	Tlw0Diag       *diag
);

/**
 * tlw0_tok_name:
 * @kind: a token kind
 *
 * Returns: (transfer none): a human-readable spelling for diagnostics
 */
const gchar *
tlw0_tok_name(
	Tlw0TokKind kind
);

G_END_DECLS

#endif /* TLW0_LEXER_H */
