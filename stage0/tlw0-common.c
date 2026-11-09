/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw0-common.c - arena, diagnostics and naming helpers for tallow0.
 */

#include "tlw0-common.h"

#include <string.h>
#include <stdarg.h>

/* ---------------------------------------------------------------------------
 * Arena: a list of g_malloc'd blocks released together.
 * ------------------------------------------------------------------------- */

struct _Tlw0Arena
{
	GPtrArray  *blocks;  /* g_free'd */
	GPtrArray  *arrays;  /* g_ptr_array_unref'd */
};

Tlw0Arena *
tlw0_arena_new(
	void
){
	Tlw0Arena *arena;

	arena = g_new0(Tlw0Arena, 1);
	arena->blocks = g_ptr_array_new_with_free_func(g_free);
	arena->arrays = g_ptr_array_new_with_free_func((GDestroyNotify)g_ptr_array_unref);
	return arena;
}

void
tlw0_arena_free(
	Tlw0Arena  *arena
){
	if (arena == NULL)
		return;
	g_ptr_array_unref(arena->arrays);
	g_ptr_array_unref(arena->blocks);
	g_free(arena);
}

gpointer
tlw0_arena_alloc(
	Tlw0Arena  *arena,
	gsize       size
){
	gpointer p;

	p = g_malloc0(size);
	g_ptr_array_add(arena->blocks, p);
	return p;
}

gchar *
tlw0_arena_strdup(
	Tlw0Arena      *arena,
	const gchar    *s
){
	if (s == NULL)
		return NULL;
	return tlw0_arena_take(arena, g_strdup(s));
}

gchar *
tlw0_arena_strndup(
	Tlw0Arena      *arena,
	const gchar    *s,
	gsize           n
){
	return tlw0_arena_take(arena, g_strndup(s, n));
}

gchar *
tlw0_arena_take(
	Tlw0Arena  *arena,
	gchar      *s
){
	if (s != NULL)
		g_ptr_array_add(arena->blocks, s);
	return s;
}

GPtrArray *
tlw0_arena_ptr_array(
	Tlw0Arena  *arena
){
	GPtrArray *a;

	a = g_ptr_array_new();
	g_ptr_array_add(arena->arrays, a);
	return a;
}

/* ---------------------------------------------------------------------------
 * Diagnostic code table. Keep in sync with docs/reference/diagnostics.org
 * (tests/support/check-diagnostics.sh compares them).
 * ------------------------------------------------------------------------- */

static const Tlw0DiagCode diag_codes[] = {
	{ "E0101", "unexpected character" },
	{ "E0102", "unterminated string literal" },
	{ "E0103", "unterminated block comment" },
	{ "E0104", "invalid escape sequence" },
	{ "E0105", "invalid number literal" },
	{ "E0106", "invalid character literal" },
	{ "E0107", "unterminated inline block" },
	{ "E0108", "invalid interpolation" },
	{ "E0201", "unexpected token" },
	{ "E0202", "expected an expression" },
	{ "E0203", "expected a type" },
	{ "E0204", "expected a pattern" },
	{ "E0205", "signature without a definition" },
	{ "E0206", "definition does not match its signature" },
	{ "E0207", "invalid assignment target" },
	{ "E0208", "invalid format specification" },
	{ "E0209", "feature not in this compiler's language subset" },
	{ "E0301", "unknown name" },
	{ "E0302", "unknown type" },
	{ "E0303", "module not found" },
	{ "E0304", "duplicate definition" },
	{ "E0305", "ambiguous name" },
	{ "E0306", "unknown variant" },
	{ "E0307", "unknown field" },
	{ "E0308", "unknown method" },
	{ "E0309", "module declaration does not match its path" },
	{ "E0310", "type does not implement the interface" },
	{ "E0311", "impl does not match its interface" },
	{ "E0401", "type mismatch" },
	{ "E0402", "wrong number of arguments" },
	{ "E0403", "not callable" },
	{ "E0404", "cannot index this value" },
	{ "E0405", "invalid operands" },
	{ "E0406", "cannot infer type" },
	{ "E0407", "assignment to an immutable binding" },
	{ "E0408", "nullable value used where a value is required" },
	{ "E0409", "missing field in constructor" },
	{ "E0410", "cannot interpolate this type" },
	{ "E0411", "condition is not bool" },
	{ "E0412", "break or continue outside a loop" },
	{ "E0413", "missing return" },
	{ "E0414", "invalid cast" },
	{ "E0415", "error handling outside a fallible function" },
	{ "E0416", "unhandled fallible call" },
	{ "E0417", "? or ok/err on a call that cannot fail" },
	{ "E0418", "duplicate field" },
	{ "E0419", "unit value used as a value" },
	{ "E0501", "non-exhaustive match" },
	{ "E0502", "unreachable match arm" },
	{ "E0503", "pattern does not match the scrutinee type" },
	{ "E0504", "guard too complex" },
	{ "E0505", "block arm produces no value" },
	{ "E0506", "guards with where must end in otherwise" },
	{ "E0601", "borrowed value used where an owned value is required" },
	{ "E0602", "returning a borrow of a local or temporary" },
	{ "E0603", "borrow of a temporary outlives its statement" },
	{ "E0604", "use of a moved value" },
	{ "E0605", "move out of a borrow" },
	{ "E0606", "escaping closure captures a mutable outer variable" },
	{ "E0607", "weak capture of a non-GObject value" },
	{ "E0608", "impure call in a pure function" },
	{ "E0609", "lambda uses a local it did not capture" },
	{ "E0701", "inline block binding is not a simple name" },
	{ "E0702", "unknown inline language" },
	{ "E0703", "value cannot cross an inline boundary" },
	{ "E0801", "invalid main signature" },
	{ "E0802", "cannot read source file" },
	{ "E0803", "GIR repository not found" },
	{ "E0804", "await outside an async function" },
	{ "E0805", "block() inside an async function" },
	{ "E0806", "inline lua without uses lua" },
	{ "E0807", "tallow built without Lua" },
};

const Tlw0DiagCode *
tlw0_diag_codes(
	guint      *out_n
){
	*out_n = G_N_ELEMENTS(diag_codes);
	return diag_codes;
}

void
tlw0_diag_init(
	Tlw0Diag   *diag
){
	diag->out = g_string_new(NULL);
	diag->errors = 0;
	diag->limit = 50;
}

void
tlw0_diag_clear(
	Tlw0Diag   *diag
){
	if (diag->out != NULL)
		g_string_free(diag->out, TRUE);
	diag->out = NULL;
}

/*
 * append_source_line:
 * Print the line @loc points into and a caret under its column.
 */
static void
append_source_line(
	GString        *out,
	const Tlw0Loc  *loc
){
	const gchar *start;
	const gchar *end;
	gint i;

	if (loc == NULL || loc->src == NULL || loc->offset > loc->src->len)
		return;
	start = loc->src->text + loc->offset;
	while (start > loc->src->text && start[-1] != '\n')
		start--;
	end = strchr(start, '\n');
	if (end == NULL)
		end = loc->src->text + loc->src->len;
	g_string_append_printf(out, " %5d | %.*s\n", loc->line, (int)(end - start), start);
	g_string_append(out, "       | ");
	for (i = 1; i < loc->col; i++)
		g_string_append_c(out, start[i - 1] == '\t' ? '\t' : ' ');
	g_string_append(out, "^\n");
}

void
tlw0_diag_error(
	Tlw0Diag       *diag,
	const Tlw0Loc  *loc,
	const gchar    *code,
	const gchar    *fmt,
	...
){
	va_list ap;
	g_autofree gchar *msg = NULL;

	diag->errors++;
	if (diag->errors > diag->limit)
		return;
	va_start(ap, fmt);
	msg = g_strdup_vprintf(fmt, ap);
	va_end(ap);
	if (loc != NULL && loc->src != NULL)
		g_string_append_printf(diag->out, "%s:%d:%d: error[%s]: %s\n",
			loc->src->path, loc->line, loc->col, code, msg);
	else
		g_string_append_printf(diag->out, "tallow0: error[%s]: %s\n", code, msg);
	append_source_line(diag->out, loc);
}

void
tlw0_diag_note(
	Tlw0Diag       *diag,
	const Tlw0Loc  *loc,
	const gchar    *fmt,
	...
){
	va_list ap;
	g_autofree gchar *msg = NULL;

	if (diag->errors > diag->limit)
		return;
	va_start(ap, fmt);
	msg = g_strdup_vprintf(fmt, ap);
	va_end(ap);
	if (loc != NULL && loc->src != NULL)
		g_string_append_printf(diag->out, "%s:%d:%d: note: %s\n",
			loc->src->path, loc->line, loc->col, msg);
	else
		g_string_append_printf(diag->out, "  note: %s\n", msg);
}

/* ---------------------------------------------------------------------------
 * Naming
 * ------------------------------------------------------------------------- */

gchar *
tlw0_snake_case(
	const gchar    *name
){
	GString *out;
	gsize i;
	gsize n;

	out = g_string_new(NULL);
	n = strlen(name);
	for (i = 0; i < n; i++) {
		gchar c;

		c = name[i];
		if (g_ascii_isupper(c)) {
			/* insert '_' before an upper-case letter that starts a word:
			 * after a lower-case letter/digit, or before "Xy" in "HTTPServer" */
			if (i > 0 && name[i - 1] != '_' &&
			    (g_ascii_islower(name[i - 1]) || g_ascii_isdigit(name[i - 1]) ||
			     (i + 1 < n && g_ascii_islower(name[i + 1]) && g_ascii_isupper(name[i - 1]))))
				g_string_append_c(out, '_');
			g_string_append_c(out, g_ascii_tolower(c));
		} else if (c == '.') {
			g_string_append_c(out, '_');
		} else {
			g_string_append_c(out, c);
		}
	}
	return g_string_free_and_steal(out);
}

gchar *
tlw0_pascal_case(
	const gchar    *name
){
	GString *out;
	gboolean up;
	const gchar *p;

	out = g_string_new(NULL);
	up = TRUE;
	for (p = name; *p != '\0'; p++) {
		if (*p == '_' || *p == '.') {
			up = TRUE;
			continue;
		}
		g_string_append_c(out, up ? g_ascii_toupper(*p) : *p);
		up = FALSE;
	}
	return g_string_free_and_steal(out);
}

static const gchar *const c_reserved[] = {
	/* C89/gnu89 keywords and GNU extensions */
	"auto", "break", "case", "char", "const", "continue", "default", "do",
	"double", "else", "enum", "extern", "float", "for", "goto", "if", "int",
	"long", "register", "return", "short", "signed", "sizeof", "static",
	"struct", "switch", "typedef", "union", "unsigned", "void", "volatile",
	"while", "asm", "typeof", "inline", "restrict", "_Bool", "bool",
	"true", "false",
	/* names generated code and GLib headers rely on */
	"main", "errno", "error", "NULL", "TRUE", "FALSE", "stdin", "stdout",
	"stderr", "environ",
	/* predefined by gcc in gnu89 mode (-std=gnu89 keeps them) */
	"unix", "linux", "i386",
	/* common libc / POSIX functions declared by GLib's includes */
	"abort", "abs", "access", "alarm", "atoi", "bcmp", "bcopy", "bzero",
	"calloc", "close", "creat", "dup", "dup2", "exit", "exp", "fabs",
	"fclose", "ffs", "floor", "fork", "free", "getenv", "index", "isalpha",
	"isdigit", "kill", "link", "log", "lseek", "malloc", "memchr", "memcmp",
	"memcpy", "memmove", "memset", "mkdir", "open", "pipe", "pow", "printf",
	"putc", "puts", "qsort", "rand", "read", "realloc", "remove", "rename",
	"rindex", "rmdir", "round", "signal", "sin", "cos", "sleep", "sqrt",
	"strcat", "strchr", "strcmp", "strcpy", "strdup", "strlen", "strncmp",
	"strstr", "system", "time", "tolower", "toupper", "unlink", "wait",
	"write", "select", "socket", "connect", "bind", "listen", "accept",
	"send", "recv", "random", "y0", "y1", "j0", "j1", "div", "ceil", "trunc",
	"truncate", "sync", "stat", "lstat", "fstat", "chdir", "chown", "chmod",
	"umask", "nice", "pause", "basename", "dirname", "clock", "exec",
	"execv", "execvp", "isatty", "ttyname", "symlink", "readlink", "utime",
	"abs", "labs", "max", "min", "assert", "offsetof", "va_list",
};

gboolean
tlw0_is_c_reserved(
	const gchar    *name
){
	gsize i;

	/* reserved prefixes: GLib, the runtime and generated helpers */
	if (g_str_has_prefix(name, "g_") || g_str_has_prefix(name, "G_") ||
	    g_str_has_prefix(name, "tlw_") || g_str_has_prefix(name, "TLW_") ||
	    g_str_has_prefix(name, "Tlw") || g_str_has_prefix(name, "__"))
		return TRUE;
	for (i = 0; i < G_N_ELEMENTS(c_reserved); i++)
		if (strcmp(c_reserved[i], name) == 0)
			return TRUE;
	return FALSE;
}
