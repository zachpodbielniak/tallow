/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw0-lexer.c - the tallow0 tokenizer.
 */

#include "tlw0-lexer.h"

#include <string.h>

typedef struct
{
	Tlw0Arena      *arena;
	Tlw0Source     *src;
	const gchar    *text;
	gsize           pos;
	gsize           end;
	gint            line;
	gint            col;
	Tlw0Diag       *diag;
	GPtrArray      *toks;
	gboolean        pending_inline; /* saw `inline`, next top-level `{` is raw */
	gint            paren_depth;
} Lexer;

static const struct { const gchar *word; Tlw0TokKind kind; } keywords[] = {
	{ "module", TLW0_TOK_KW_MODULE },
	{ "import", TLW0_TOK_KW_IMPORT },
	{ "as", TLW0_TOK_KW_AS },
	{ "extern", TLW0_TOK_KW_EXTERN },
	{ "fn", TLW0_TOK_KW_FN },
	{ "type", TLW0_TOK_KW_TYPE },
	{ "struct", TLW0_TOK_KW_STRUCT },
	{ "let", TLW0_TOK_KW_LET },
	{ "var", TLW0_TOK_KW_VAR },
	{ "return", TLW0_TOK_KW_RETURN },
	{ "if", TLW0_TOK_KW_IF },
	{ "else", TLW0_TOK_KW_ELSE },
	{ "match", TLW0_TOK_KW_MATCH },
	{ "while", TLW0_TOK_KW_WHILE },
	{ "for", TLW0_TOK_KW_FOR },
	{ "in", TLW0_TOK_KW_IN },
	{ "break", TLW0_TOK_KW_BREAK },
	{ "continue", TLW0_TOK_KW_CONTINUE },
	{ "true", TLW0_TOK_KW_TRUE },
	{ "false", TLW0_TOK_KW_FALSE },
	{ "none", TLW0_TOK_KW_NONE },
	{ "some", TLW0_TOK_KW_SOME },
	{ "own", TLW0_TOK_KW_OWN },
	{ "borrow", TLW0_TOK_KW_BORROW },
	{ "move", TLW0_TOK_KW_MOVE },
	{ "inline", TLW0_TOK_KW_INLINE },
	{ "is", TLW0_TOK_KW_IS },
	{ "pure", TLW0_TOK_KW_PURE },
	{ "async", TLW0_TOK_KW_ASYNC },
	{ "await", TLW0_TOK_KW_AWAIT },
	{ "iface", TLW0_TOK_KW_IFACE },
	{ "impl", TLW0_TOK_KW_IMPL },
};

static const gchar *const tok_names[TLW0_TOK_COUNT] = {
	"end of file", "identifier", "integer", "float", "string", "heredoc",
	"character", "inline block",
	"`module`", "`import`", "`as`", "`extern`", "`fn`", "`type`", "`struct`",
	"`let`", "`var`", "`return`", "`if`", "`else`", "`match`", "`while`",
	"`for`", "`in`", "`break`", "`continue`", "`true`", "`false`", "`none`",
	"`some`", "`ok`", "`err`", "`own`", "`borrow`", "`move`", "`inline`",
	"`is`", "`free`", "`prefix`", "`where`", "`pure`", "`async`", "`await`",
	"`iface`", "`impl`", "`test`", "`weak`",
	"`(`", "`)`", "`{`", "`}`", "`[`", "`]`", "`,`", "`;`", "`:`", "`::`",
	"`.`", "`..`", "`->`", "`=>`", "`?`", "`??`", "`!`", "`=`", "`+=`",
	"`-=`", "`*=`", "`/=`", "`%=`", "`==`", "`!=`", "`<`", "`<=`", "`>`",
	"`>=`", "`+`", "`-`", "`*`", "`/`", "`%`", "`&&`", "`||`", "`&`", "`|`",
	"`^`", "`~`", "`<<`", "`>>`", "`|>`", "`\\`", "`@`", "`$(`", "`_`",
};

const gchar *
tlw0_tok_name(
	Tlw0TokKind kind
){
	if ((guint)kind >= TLW0_TOK_COUNT)
		return "token";
	return tok_names[kind];
}

static gchar
peek(
	Lexer  *lx,
	gsize   ahead
){
	if (lx->pos + ahead >= lx->end)
		return '\0';
	return lx->text[lx->pos + ahead];
}

/* advance one byte, keeping line/column in step */
static void
bump(
	Lexer  *lx
){
	if (lx->pos >= lx->end)
		return;
	if (lx->text[lx->pos] == '\n') {
		lx->line++;
		lx->col = 1;
	} else {
		lx->col++;
	}
	lx->pos++;
}

static Tlw0Loc
here(
	Lexer  *lx
){
	Tlw0Loc loc;

	loc.src = lx->src;
	loc.line = lx->line;
	loc.col = lx->col;
	loc.offset = lx->pos;
	return loc;
}

static Tlw0Token *
push(
	Lexer          *lx,
	Tlw0TokKind     kind,
	const Tlw0Loc  *loc,
	gchar          *text
){
	Tlw0Token *t;

	t = TLW0_NEW(lx->arena, Tlw0Token);
	t->kind = kind;
	t->loc = *loc;
	t->text = text;
	t->len = lx->pos - loc->offset;
	g_ptr_array_add(lx->toks, t);
	return t;
}

/*
 * skip_trivia:
 * Whitespace, block comments and a leading #! line. Returns FALSE after
 * reporting an unterminated comment.
 */
static void
skip_trivia(
	Lexer  *lx
){
	for (;;) {
		gchar c;

		c = peek(lx, 0);
		if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
			bump(lx);
			continue;
		}
		if (c == '#' && peek(lx, 1) == '!' && lx->pos == 0) {
			while (lx->pos < lx->end && peek(lx, 0) != '\n')
				bump(lx);
			continue;
		}
		if (c == '/' && peek(lx, 1) == '*') {
			Tlw0Loc start;

			start = here(lx);
			bump(lx);
			bump(lx);
			while (lx->pos < lx->end && !(peek(lx, 0) == '*' && peek(lx, 1) == '/'))
				bump(lx);
			if (lx->pos >= lx->end) {
				tlw0_diag_error(lx->diag, &start, "E0103", "unterminated block comment");
				return;
			}
			bump(lx);
			bump(lx);
			continue;
		}
		return;
	}
}

static gboolean scan_string_body(Lexer *lx, const Tlw0Loc *start, gboolean heredoc);

/*
 * scan_interp:
 * Inside a string, positioned just after `${`. Skips to the matching `}`
 * honouring nested braces and nested string literals.
 */
static gboolean
scan_interp(
	Lexer          *lx,
	const Tlw0Loc  *start
){
	gint depth;

	depth = 1;
	while (lx->pos < lx->end) {
		gchar c;

		c = peek(lx, 0);
		if (c == '"') {
			Tlw0Loc inner;

			inner = here(lx);
			bump(lx);
			if (!scan_string_body(lx, &inner, FALSE))
				return FALSE;
			continue;
		}
		if (c == '{')
			depth++;
		else if (c == '}') {
			depth--;
			if (depth == 0) {
				bump(lx);
				return TRUE;
			}
		} else if (c == '\n') {
			break;
		}
		bump(lx);
	}
	tlw0_diag_error(lx->diag, start, "E0108", "unterminated `${` in string literal");
	return FALSE;
}

/*
 * scan_string_body:
 * Positioned after the opening quote(s); consumes through the closing
 * quote(s). Escapes are validated later by the parser, which decodes them.
 */
static gboolean
scan_string_body(
	Lexer          *lx,
	const Tlw0Loc  *start,
	gboolean        heredoc
){
	while (lx->pos < lx->end) {
		gchar c;

		c = peek(lx, 0);
		if (heredoc) {
			if (c == '"' && peek(lx, 1) == '"' && peek(lx, 2) == '"') {
				bump(lx);
				bump(lx);
				bump(lx);
				return TRUE;
			}
		} else if (c == '"') {
			bump(lx);
			return TRUE;
		} else if (c == '\n') {
			break;
		}
		if (c == '\\') {
			bump(lx);
			bump(lx);
			continue;
		}
		if (c == '$' && peek(lx, 1) == '{') {
			Tlw0Loc istart;

			istart = here(lx);
			bump(lx);
			bump(lx);
			if (!scan_interp(lx, &istart))
				return FALSE;
			continue;
		}
		bump(lx);
	}
	tlw0_diag_error(lx->diag, start, "E0102", "unterminated string literal");
	return FALSE;
}

static void
lex_string(
	Lexer  *lx
){
	Tlw0Loc start;
	gboolean heredoc;
	gsize body;
	gsize close;

	start = here(lx);
	heredoc = peek(lx, 1) == '"' && peek(lx, 2) == '"';
	bump(lx);
	if (heredoc) {
		bump(lx);
		bump(lx);
	}
	body = lx->pos;
	if (!scan_string_body(lx, &start, heredoc)) {
		/* recover at end of line */
		push(lx, TLW0_TOK_STRING, &start, tlw0_arena_strdup(lx->arena, ""));
		return;
	}
	close = lx->pos - (heredoc ? 3 : 1);
	push(lx, heredoc ? TLW0_TOK_HEREDOC : TLW0_TOK_STRING, &start,
		tlw0_arena_strndup(lx->arena, lx->text + body, close - body));
}

static void
lex_char(
	Lexer  *lx
){
	Tlw0Loc start;
	gsize body;

	start = here(lx);
	bump(lx);
	body = lx->pos;
	/* an escape consumes the backslash and the escaped byte ('\'') */
	if (peek(lx, 0) == '\\') {
		bump(lx);
		bump(lx);
	}
	while (lx->pos < lx->end && peek(lx, 0) != '\'' && peek(lx, 0) != '\n')
		bump(lx);
	if (peek(lx, 0) != '\'') {
		tlw0_diag_error(lx->diag, &start, "E0106", "unterminated character literal");
		push(lx, TLW0_TOK_CHAR, &start, tlw0_arena_strdup(lx->arena, "0"));
		return;
	}
	bump(lx);
	push(lx, TLW0_TOK_CHAR, &start,
		tlw0_arena_strndup(lx->arena, lx->text + body, lx->pos - 1 - body));
}

static void
lex_number(
	Lexer  *lx
){
	Tlw0Loc start;
	gboolean is_float;
	GString *digits;

	start = here(lx);
	is_float = FALSE;
	digits = g_string_new(NULL);
	if (peek(lx, 0) == '0' && (peek(lx, 1) == 'x' || peek(lx, 1) == 'b' || peek(lx, 1) == 'o')) {
		g_string_append_c(digits, peek(lx, 0));
		g_string_append_c(digits, peek(lx, 1));
		bump(lx);
		bump(lx);
		while (g_ascii_isxdigit(peek(lx, 0)) || peek(lx, 0) == '_') {
			if (peek(lx, 0) != '_')
				g_string_append_c(digits, peek(lx, 0));
			bump(lx);
		}
	} else {
		while (g_ascii_isdigit(peek(lx, 0)) || peek(lx, 0) == '_') {
			if (peek(lx, 0) != '_')
				g_string_append_c(digits, peek(lx, 0));
			bump(lx);
		}
		/* a '.' followed by a digit makes a float; `0..n` stays an int */
		if (peek(lx, 0) == '.' && g_ascii_isdigit(peek(lx, 1))) {
			is_float = TRUE;
			g_string_append_c(digits, '.');
			bump(lx);
			while (g_ascii_isdigit(peek(lx, 0)) || peek(lx, 0) == '_') {
				if (peek(lx, 0) != '_')
					g_string_append_c(digits, peek(lx, 0));
				bump(lx);
			}
		}
		if ((peek(lx, 0) == 'e' || peek(lx, 0) == 'E') &&
		    (g_ascii_isdigit(peek(lx, 1)) ||
		     ((peek(lx, 1) == '-' || peek(lx, 1) == '+') && g_ascii_isdigit(peek(lx, 2))))) {
			is_float = TRUE;
			g_string_append_c(digits, 'e');
			bump(lx);
			if (peek(lx, 0) == '-' || peek(lx, 0) == '+') {
				g_string_append_c(digits, peek(lx, 0));
				bump(lx);
			}
			while (g_ascii_isdigit(peek(lx, 0))) {
				g_string_append_c(digits, peek(lx, 0));
				bump(lx);
			}
		}
	}
	if (g_ascii_isalpha(peek(lx, 0)) || peek(lx, 0) == '_') {
		tlw0_diag_error(lx->diag, &start, "E0105", "invalid number literal");
		while (g_ascii_isalnum(peek(lx, 0)) || peek(lx, 0) == '_')
			bump(lx);
	}
	push(lx, is_float ? TLW0_TOK_FLOAT : TLW0_TOK_INT, &start,
		tlw0_arena_take(lx->arena, g_string_free_and_steal(digits)));
}

/*
 * lex_raw_block:
 * Positioned at the `{` opening an inline block body. Captures everything
 * up to the matching `}` as one RAW_BLOCK token, counting braces outside
 * double-quoted strings and C block comments.
 */
static void
lex_raw_block(
	Lexer  *lx
){
	Tlw0Loc start;
	gint depth;
	gsize body;

	start = here(lx);
	bump(lx);
	body = lx->pos;
	depth = 1;
	while (lx->pos < lx->end) {
		gchar c;

		c = peek(lx, 0);
		if (c == '"') {
			bump(lx);
			while (lx->pos < lx->end && peek(lx, 0) != '"' && peek(lx, 0) != '\n') {
				if (peek(lx, 0) == '\\')
					bump(lx);
				bump(lx);
			}
			bump(lx);
			continue;
		}
		if (c == '/' && peek(lx, 1) == '*') {
			bump(lx);
			bump(lx);
			while (lx->pos < lx->end && !(peek(lx, 0) == '*' && peek(lx, 1) == '/'))
				bump(lx);
			bump(lx);
			bump(lx);
			continue;
		}
		if (c == '{')
			depth++;
		else if (c == '}') {
			depth--;
			if (depth == 0)
				break;
		}
		bump(lx);
	}
	if (lx->pos >= lx->end) {
		tlw0_diag_error(lx->diag, &start, "E0107", "unterminated inline block");
		push(lx, TLW0_TOK_RAW_BLOCK, &start, tlw0_arena_strdup(lx->arena, ""));
		return;
	}
	{
		Tlw0Token *t;
		gsize close;

		close = lx->pos;
		bump(lx);
		t = push(lx, TLW0_TOK_RAW_BLOCK, &start,
			tlw0_arena_strndup(lx->arena, lx->text + body, close - body));
		/* remember where the body starts for #line mapping */
		t->loc.offset = start.offset;
	}
}

static Tlw0TokKind
keyword_kind(
	const gchar    *word
){
	gsize i;

	for (i = 0; i < G_N_ELEMENTS(keywords); i++)
		if (strcmp(keywords[i].word, word) == 0)
			return keywords[i].kind;
	return TLW0_TOK_IDENT;
}

/* two- and one-character punctuation, longest match first */
static gboolean
lex_punct(
	Lexer  *lx
){
	static const struct { const gchar *s; Tlw0TokKind k; } ops[] = {
		{ "::", TLW0_TOK_COLONCOLON }, { "..", TLW0_TOK_DOTDOT },
		{ "->", TLW0_TOK_ARROW }, { "=>", TLW0_TOK_FATARROW },
		{ "??", TLW0_TOK_QQ }, { "+=", TLW0_TOK_PLUSEQ },
		{ "-=", TLW0_TOK_MINUSEQ }, { "*=", TLW0_TOK_STAREQ },
		{ "/=", TLW0_TOK_SLASHEQ }, { "%=", TLW0_TOK_PERCENTEQ },
		{ "==", TLW0_TOK_EQ }, { "!=", TLW0_TOK_NE },
		{ "<=", TLW0_TOK_LE }, { ">=", TLW0_TOK_GE },
		{ "&&", TLW0_TOK_AMPAMP }, { "||", TLW0_TOK_PIPEPIPE },
		{ "<<", TLW0_TOK_SHL }, { ">>", TLW0_TOK_SHR },
		{ "|>", TLW0_TOK_PIPEGT }, { "$(", TLW0_TOK_DOLLARPAREN },
		{ "(", TLW0_TOK_LPAREN }, { ")", TLW0_TOK_RPAREN },
		{ "{", TLW0_TOK_LBRACE }, { "}", TLW0_TOK_RBRACE },
		{ "[", TLW0_TOK_LBRACKET }, { "]", TLW0_TOK_RBRACKET },
		{ ",", TLW0_TOK_COMMA }, { ";", TLW0_TOK_SEMI },
		{ ":", TLW0_TOK_COLON }, { ".", TLW0_TOK_DOT },
		{ "?", TLW0_TOK_QUESTION }, { "!", TLW0_TOK_BANG },
		{ "=", TLW0_TOK_ASSIGN }, { "<", TLW0_TOK_LT }, { ">", TLW0_TOK_GT },
		{ "+", TLW0_TOK_PLUS }, { "-", TLW0_TOK_MINUS },
		{ "*", TLW0_TOK_STAR }, { "/", TLW0_TOK_SLASH },
		{ "%", TLW0_TOK_PERCENT }, { "&", TLW0_TOK_AMP },
		{ "|", TLW0_TOK_PIPE }, { "^", TLW0_TOK_CARET },
		{ "~", TLW0_TOK_TILDE }, { "\\", TLW0_TOK_BACKSLASH },
		{ "@", TLW0_TOK_AT },
	};
	gsize i;

	for (i = 0; i < G_N_ELEMENTS(ops); i++) {
		gsize n;
		Tlw0Loc start;

		n = strlen(ops[i].s);
		if (lx->pos + n > lx->end || strncmp(lx->text + lx->pos, ops[i].s, n) != 0)
			continue;
		start = here(lx);
		while (n-- > 0)
			bump(lx);
		push(lx, ops[i].k, &start, NULL);
		if (ops[i].k == TLW0_TOK_LPAREN || ops[i].k == TLW0_TOK_DOLLARPAREN)
			lx->paren_depth++;
		else if (ops[i].k == TLW0_TOK_RPAREN && lx->paren_depth > 0)
			lx->paren_depth--;
		return TRUE;
	}
	return FALSE;
}

GPtrArray *
tlw0_lex(
	Tlw0Arena      *arena,
	Tlw0Source     *src,
	const Tlw0Loc  *base,
	gsize           start,
	gsize           end,
	Tlw0Diag       *diag
){
	Lexer lx;
	Tlw0Loc eof;

	memset(&lx, 0, sizeof(lx));
	lx.arena = arena;
	lx.src = src;
	lx.text = src->text;
	lx.pos = start;
	lx.end = end;
	lx.line = base != NULL ? base->line : 1;
	lx.col = base != NULL ? base->col : 1;
	lx.diag = diag;
	lx.toks = tlw0_arena_ptr_array(arena);

	for (;;) {
		gchar c;

		skip_trivia(&lx);
		if (lx.pos >= lx.end)
			break;
		c = peek(&lx, 0);

		/* identifiers and keywords */
		if (g_ascii_isalpha(c) || c == '_') {
			Tlw0Loc s;
			gsize b;
			gchar *word;
			Tlw0TokKind k;

			s = here(&lx);
			b = lx.pos;
			while (g_ascii_isalnum(peek(&lx, 0)) || peek(&lx, 0) == '_')
				bump(&lx);
			word = tlw0_arena_strndup(arena, lx.text + b, lx.pos - b);
			if (strcmp(word, "_") == 0)
				k = TLW0_TOK_UNDERSCORE;
			else
				k = keyword_kind(word);
			push(&lx, k, &s, word);
			if (k == TLW0_TOK_KW_INLINE) {
				lx.pending_inline = TRUE;
				lx.paren_depth = 0;
			}
			continue;
		}
		if (g_ascii_isdigit(c)) {
			lex_number(&lx);
			continue;
		}
		if (c == '"') {
			lex_string(&lx);
			continue;
		}
		if (c == '\'') {
			lex_char(&lx);
			continue;
		}
		if (c == '{' && lx.pending_inline && lx.paren_depth == 0) {
			lx.pending_inline = FALSE;
			lex_raw_block(&lx);
			continue;
		}
		if (c == '/' && peek(&lx, 1) == '/') {
			Tlw0Loc s;

			s = here(&lx);
			tlw0_diag_error(diag, &s, "E0101", "`//` comments are not Tallow; use /* ... */");
			while (lx.pos < lx.end && peek(&lx, 0) != '\n')
				bump(&lx);
			continue;
		}
		if (lex_punct(&lx))
			continue;
		{
			Tlw0Loc s;

			s = here(&lx);
			tlw0_diag_error(diag, &s, "E0101", "unexpected character `%c`", c);
			bump(&lx);
		}
	}
	eof = here(&lx);
	push(&lx, TLW0_TOK_EOF, &eof, NULL);
	return lx.toks;
}
