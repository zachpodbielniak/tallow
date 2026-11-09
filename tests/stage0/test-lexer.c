/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * test-lexer.c - tallow0 tokenizer: every token class, literals,
 * interpolation scanning, inline raw blocks, and error recovery.
 */

#include "tlw0-lexer.h"

#include <string.h>

typedef struct
{
	Tlw0Arena  *arena;
	Tlw0Diag    diag;
	Tlw0Source  src;
	GPtrArray  *toks;
} Fx;

static void
lex(
	Fx             *fx,
	const gchar    *text
){
	fx->arena = tlw0_arena_new();
	tlw0_diag_init(&fx->diag);
	fx->src.path = (gchar *)"t.tlw";
	fx->src.text = tlw0_arena_strdup(fx->arena, text);
	fx->src.len = strlen(text);
	fx->toks = tlw0_lex(fx->arena, &fx->src, NULL, 0, fx->src.len, &fx->diag);
}

static void
done(
	Fx *fx
){
	tlw0_diag_clear(&fx->diag);
	tlw0_arena_free(fx->arena);
}

static Tlw0Token *
T(
	Fx     *fx,
	guint   i
){
	return g_ptr_array_index(fx->toks, i);
}

static void
test_keywords_and_idents(
	void
){
	Fx fx;

	lex(&fx, "fn main let var match _ _x Foo own borrow inline is as");
	g_assert_cmpint(T(&fx, 0)->kind, ==, TLW0_TOK_KW_FN);
	g_assert_cmpint(T(&fx, 1)->kind, ==, TLW0_TOK_IDENT);
	g_assert_cmpstr(T(&fx, 1)->text, ==, "main");
	g_assert_cmpint(T(&fx, 2)->kind, ==, TLW0_TOK_KW_LET);
	g_assert_cmpint(T(&fx, 3)->kind, ==, TLW0_TOK_KW_VAR);
	g_assert_cmpint(T(&fx, 4)->kind, ==, TLW0_TOK_KW_MATCH);
	g_assert_cmpint(T(&fx, 5)->kind, ==, TLW0_TOK_UNDERSCORE);
	g_assert_cmpint(T(&fx, 6)->kind, ==, TLW0_TOK_IDENT);
	g_assert_cmpstr(T(&fx, 7)->text, ==, "Foo");
	g_assert_cmpint(T(&fx, 8)->kind, ==, TLW0_TOK_KW_OWN);
	g_assert_cmpint(T(&fx, 9)->kind, ==, TLW0_TOK_KW_BORROW);
	g_assert_cmpint(T(&fx, 10)->kind, ==, TLW0_TOK_KW_INLINE);
	g_assert_cmpint(T(&fx, 11)->kind, ==, TLW0_TOK_KW_IS);
	g_assert_cmpint(T(&fx, 12)->kind, ==, TLW0_TOK_KW_AS);
	g_assert_cmpint(T(&fx, 13)->kind, ==, TLW0_TOK_EOF);
	/* contextual words stay identifiers */
	done(&fx);
	lex(&fx, "ok err free prefix where test");
	{
		guint i;

		for (i = 0; i < 6; i++)
			g_assert_cmpint(T(&fx, i)->kind, ==, TLW0_TOK_IDENT);
	}
	g_assert_cmpuint(fx.diag.errors, ==, 0);
	done(&fx);
}

static void
test_punctuation(
	void
){
	Fx fx;
	static const Tlw0TokKind want[] = {
		TLW0_TOK_COLONCOLON, TLW0_TOK_DOTDOT, TLW0_TOK_ARROW, TLW0_TOK_FATARROW,
		TLW0_TOK_QQ, TLW0_TOK_QUESTION, TLW0_TOK_EQ, TLW0_TOK_NE, TLW0_TOK_LE, TLW0_TOK_GE,
		TLW0_TOK_AMPAMP, TLW0_TOK_PIPEPIPE, TLW0_TOK_PIPEGT, TLW0_TOK_PIPE, TLW0_TOK_SHL,
		TLW0_TOK_SHR, TLW0_TOK_PLUSEQ, TLW0_TOK_BACKSLASH, TLW0_TOK_AT, TLW0_TOK_DOLLARPAREN,
		TLW0_TOK_RPAREN, TLW0_TOK_DOT, TLW0_TOK_BANG, TLW0_TOK_EOF
	};
	guint i;

	lex(&fx, ":: .. -> => ?? ? == != <= >= && || |> | << >> += \\ @ $( ) . !");
	for (i = 0; i < G_N_ELEMENTS(want); i++)
		g_assert_cmpint(T(&fx, i)->kind, ==, want[i]);
	g_assert_cmpuint(fx.diag.errors, ==, 0);
	done(&fx);
}

static void
test_numbers(
	void
){
	Fx fx;

	lex(&fx, "42 1_000 0xff 0b101 3.25 1e9 2.5e-3 0..10 x.0");
	g_assert_cmpint(T(&fx, 0)->kind, ==, TLW0_TOK_INT);
	g_assert_cmpstr(T(&fx, 1)->text, ==, "1000");
	g_assert_cmpstr(T(&fx, 2)->text, ==, "0xff");
	g_assert_cmpstr(T(&fx, 3)->text, ==, "0b101");
	g_assert_cmpint(T(&fx, 4)->kind, ==, TLW0_TOK_FLOAT);
	g_assert_cmpint(T(&fx, 5)->kind, ==, TLW0_TOK_FLOAT);
	g_assert_cmpstr(T(&fx, 6)->text, ==, "2.5e-3");
	/* `0..10` is int, range, int */
	g_assert_cmpint(T(&fx, 7)->kind, ==, TLW0_TOK_INT);
	g_assert_cmpint(T(&fx, 8)->kind, ==, TLW0_TOK_DOTDOT);
	g_assert_cmpint(T(&fx, 9)->kind, ==, TLW0_TOK_INT);
	g_assert_cmpint(T(&fx, 11)->kind, ==, TLW0_TOK_DOT);
	g_assert_cmpuint(fx.diag.errors, ==, 0);
	done(&fx);
	lex(&fx, "12abc");
	g_assert_cmpuint(fx.diag.errors, ==, 1);
	g_assert_nonnull(strstr(fx.diag.out->str, "E0105"));
	done(&fx);
}

static void
test_strings(
	void
){
	Fx fx;

	/* interpolation braces and nested strings stay inside one token */
	lex(&fx, "\"a ${b} ${m[\"k\"] ?? \"}\"} c\" 'x' '\\n' \"\"\"\n  doc\n  \"\"\"");
	g_assert_cmpint(T(&fx, 0)->kind, ==, TLW0_TOK_STRING);
	g_assert_cmpstr(T(&fx, 0)->text, ==, "a ${b} ${m[\"k\"] ?? \"}\"} c");
	g_assert_cmpint(T(&fx, 1)->kind, ==, TLW0_TOK_CHAR);
	g_assert_cmpstr(T(&fx, 1)->text, ==, "x");
	g_assert_cmpstr(T(&fx, 2)->text, ==, "\\n");
	g_assert_cmpint(T(&fx, 3)->kind, ==, TLW0_TOK_HEREDOC);
	g_assert_cmpuint(fx.diag.errors, ==, 0);
	done(&fx);

	/* regression: an escaped quote does not end a character literal */
	lex(&fx, "'\\'' '\\\\' x");
	g_assert_cmpint(T(&fx, 0)->kind, ==, TLW0_TOK_CHAR);
	g_assert_cmpstr(T(&fx, 0)->text, ==, "\\'");
	g_assert_cmpstr(T(&fx, 1)->text, ==, "\\\\");
	g_assert_cmpint(T(&fx, 2)->kind, ==, TLW0_TOK_IDENT);
	g_assert_cmpuint(fx.diag.errors, ==, 0);
	done(&fx);

	lex(&fx, "\"unterminated\nfn");
	g_assert_cmpuint(fx.diag.errors, >=, 1);
	g_assert_nonnull(strstr(fx.diag.out->str, "E0102"));
	done(&fx);

	lex(&fx, "\"a ${b\"");
	g_assert_cmpuint(fx.diag.errors, >=, 1);
	done(&fx);
}

static void
test_comments_and_locations(
	void
){
	Fx fx;

	lex(&fx, "#!/usr/bin/env tallow run\n/* c\n c */ fn\n\tx");
	g_assert_cmpint(T(&fx, 0)->kind, ==, TLW0_TOK_KW_FN);
	g_assert_cmpint(T(&fx, 0)->loc.line, ==, 3);
	g_assert_cmpint(T(&fx, 0)->loc.col, ==, 7);
	g_assert_cmpint(T(&fx, 1)->loc.line, ==, 4);
	g_assert_cmpint(T(&fx, 1)->loc.col, ==, 2);
	done(&fx);

	lex(&fx, "a // b\nc");
	g_assert_cmpuint(fx.diag.errors, ==, 1);
	g_assert_nonnull(strstr(fx.diag.out->str, "E0101"));
	g_assert_cmpint(T(&fx, 1)->kind, ==, TLW0_TOK_IDENT);
	done(&fx);

	lex(&fx, "/* never closed");
	g_assert_nonnull(strstr(fx.diag.out->str, "E0103"));
	done(&fx);

	lex(&fx, "a ` b");
	g_assert_nonnull(strstr(fx.diag.out->str, "E0101"));
	g_assert_cmpint(T(&fx, 1)->kind, ==, TLW0_TOK_IDENT);
	done(&fx);
}

static void
test_inline_raw_block(
	void
){
	Fx fx;

	lex(&fx, "inline c (x) -> u32 { if (x) { return \"}\"[0]; } /* } */ }; y");
	g_assert_cmpint(T(&fx, 0)->kind, ==, TLW0_TOK_KW_INLINE);
	g_assert_cmpint(T(&fx, 7)->kind, ==, TLW0_TOK_RAW_BLOCK);
	g_assert_cmpstr(T(&fx, 7)->text, ==, " if (x) { return \"}\"[0]; } /* } */ ");
	g_assert_cmpint(T(&fx, 8)->kind, ==, TLW0_TOK_SEMI);
	g_assert_cmpstr(T(&fx, 9)->text, ==, "y");
	done(&fx);

	lex(&fx, "inline c () { unclosed");
	g_assert_nonnull(strstr(fx.diag.out->str, "E0107"));
	done(&fx);
}

int
main(
	int     argc,
	char  **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/lexer/keywords", test_keywords_and_idents);
	g_test_add_func("/lexer/punctuation", test_punctuation);
	g_test_add_func("/lexer/numbers", test_numbers);
	g_test_add_func("/lexer/strings", test_strings);
	g_test_add_func("/lexer/comments-locations", test_comments_and_locations);
	g_test_add_func("/lexer/inline-raw", test_inline_raw_block);
	return g_test_run();
}
