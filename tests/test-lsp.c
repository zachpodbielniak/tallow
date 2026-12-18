/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * test-lsp.c - `tallow lsp` (tallow 0.26): scripted, eglot-like sessions
 * covering every method the server advertises. Each test writes a small
 * workspace (a program and a module under lib/), feeds the server a
 * session on stdin and checks the replies on stdout, by request id.
 * Hermetic: only Tallow sources, no GIR namespaces.
 */

#include "tlw-test.h"

#include <stdarg.h>
#include <string.h>

/* ---- the workspace ---- */

static const gchar *LIB_SRC =
	"module shapes;\n"
	"\n"
	"/* something with an area */\n"
	"iface Area {\n"
	"\tfn area(self) -> f64;\n"
	"}\n"
	"\n"
	"/* a circle */\n"
	"struct Circle {\n"
	"\tr: f64,\n"
	"}\n"
	"\n"
	"impl Area for Circle {\n"
	"\tfn area(self) -> f64 {\n"
	"\t\treturn 3.0 * self.r * self.r;\n"
	"\t}\n"
	"}\n"
	"\n"
	"type Shape =\n"
	"\t| Round { radius: f64 }\n"
	"\t| Square { side: f64 };\n"
	"\n"
	"/* make a circle */\n"
	"fn circle(r: f64) -> own Circle {\n"
	"\treturn Circle { r = r };\n"
	"}\n";

static const gchar *MAIN_SRC =
	"import shapes;\n"
	"\n"
	"struct Point {\n"
	"\t/* the x coordinate */\n"
	"\tx: i64,\n"
	"\ty: i64,\n"
	"\tname: own str,\n"
	"}\n"
	"\n"
	"/* the distance squared */\n"
	"fn dist(p: Point, q: Point) -> i64 {\n"
	"\tlet dx = p.x - q.x;\n"
	"\tlet dy = p.y - q.y;\n"
	"\treturn dx * dx + dy * dy;\n"
	"}\n"
	"\n"
	"fn point_norm(p: Point) -> i64 {\n"
	"\treturn dist(p, p);\n"
	"}\n"
	"\n"
	"fn twice(n: i64) -> i64 {\n"
	"\treturn n * 2;\n"
	"}\n"
	"\n"
	"fn main() {\n"
	"\tlet p = Point { x = 1, y = 2, name = \"a\".dup() };\n"
	"\tvar total = 0;\n"
	"\tfor i in 0..3 {\n"
	"\t\tlet inner = i * 2;\n"
	"\t\ttotal += inner;\n"
	"\t}\n"
	"\tlet c = shapes.circle(2.0);\n"
	"\tprint(\"${dist(p, p)} ${twice(total)} ${c.area()} ${p.name.len()}\");\n"
	"}\n"
	"\n"
	"test \"twice doubles\" {\n"
	"\tassert(twice(2) == 4);\n"
	"}\n"
	"\n"
	"/*\n"
	" * the end\n"
	" */\n";

typedef struct
{
	gchar *dir;
	gchar *main_path;
	gchar *lib_path;
	gchar *main_uri;
	gchar *lib_uri;
	gchar *root_uri;
} Ws;

static void
ws_init(
	Ws             *ws,
	const gchar    *tag,
	const gchar    *main_src
){
	g_autofree gchar *lib = NULL;

	ws->dir = tlw_test_tmpdir(tag);
	lib = g_build_filename(ws->dir, "lib", NULL);
	g_mkdir_with_parents(lib, 0755);
	ws->main_path = g_build_filename(ws->dir, "main.tlw", NULL);
	ws->lib_path = g_build_filename(lib, "shapes.tlw", NULL);
	g_assert_true(g_file_set_contents(ws->main_path, main_src, -1, NULL));
	g_assert_true(g_file_set_contents(ws->lib_path, LIB_SRC, -1, NULL));
	ws->main_uri = g_filename_to_uri(ws->main_path, NULL, NULL);
	ws->lib_uri = g_filename_to_uri(ws->lib_path, NULL, NULL);
	ws->root_uri = g_filename_to_uri(ws->dir, NULL, NULL);
}

static void
ws_clear(
	Ws     *ws
){
	g_free(ws->dir);
	g_free(ws->main_path);
	g_free(ws->lib_path);
	g_free(ws->main_uri);
	g_free(ws->lib_uri);
	g_free(ws->root_uri);
}

/* ---- sessions ---- */

/* a JSON string literal */
static gchar *
jstr(
	const gchar    *s
){
	GString *out = g_string_new("\"");

	for (; *s != '\0'; s++) {
		if (*s == '"' || *s == '\\')
			g_string_append_printf(out, "\\%c", *s);
		else if (*s == '\n')
			g_string_append(out, "\\n");
		else if (*s == '\t')
			g_string_append(out, "\\t");
		else
			g_string_append_c(out, *s);
	}
	g_string_append_c(out, '"');
	return g_string_free(out, FALSE);
}

/* append one framed message (printf-style) */
static void
msg(
	GString        *in,
	const gchar    *fmt,
	...
){
	va_list ap;
	g_autofree gchar *body = NULL;

	va_start(ap, fmt);
	body = g_strdup_vprintf(fmt, ap);
	va_end(ap);
	g_string_append_printf(in, "Content-Length: %u\r\n\r\n%s", (guint)strlen(body), body);
}

/* initialize (utf-8 positions, snippets, progress) with the workspace and lib/ as include dir */
static void
init_msg(
	GString        *in,
	const Ws       *ws,
	gboolean        utf8,
	const gchar    *extra_opts
){
	g_autofree gchar *lib = g_build_filename(ws->dir, "lib", NULL);
	g_autofree gchar *jlib = jstr(lib);

	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":0,\"method\":\"initialize\",\"params\":{\"processId\":null,\"rootUri\":\"%s\","
		"\"capabilities\":{\"general\":{\"positionEncodings\":[%s\"utf-16\"]},\"window\":{\"workDoneProgress\":true},"
		"\"workspace\":{\"didChangeWatchedFiles\":{\"dynamicRegistration\":true}},"
		"\"textDocument\":{\"completion\":{\"completionItem\":{\"snippetSupport\":true}}}},"
		"\"initializationOptions\":{\"includeDirs\":[%s]%s}}}",
		ws->root_uri, utf8 ? "\"utf-32\",\"utf-8\"," : "", jlib, extra_opts != NULL ? extra_opts : "");
	msg(in, "{\"jsonrpc\":\"2.0\",\"method\":\"initialized\",\"params\":{}}");
}

static void
open_msg(
	GString        *in,
	const gchar    *uri,
	const gchar    *text
){
	g_autofree gchar *j = jstr(text);

	msg(in, "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{\"uri\":\"%s\",\"languageId\":\"tallow\",\"version\":1,\"text\":%s}}}", uri, j);
}

static void
change_msg(
	GString        *in,
	const gchar    *uri,
	gint            version,
	const gchar    *text
){
	g_autofree gchar *j = jstr(text);

	msg(in, "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didChange\",\"params\":{\"textDocument\":{\"uri\":\"%s\",\"version\":%d},\"contentChanges\":[{\"text\":%s}]}}", uri, version, j);
}

/* a request about a position */
static void
at_msg(
	GString        *in,
	gint            id,
	const gchar    *method,
	const gchar    *uri,
	gint            line,
	gint            ch,
	const gchar    *extra
){
	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"%s\",\"params\":{\"textDocument\":{\"uri\":\"%s\"},\"position\":{\"line\":%d,\"character\":%d}%s}}",
		id, method, uri, line, ch, extra != NULL ? extra : "");
}

/* a request about a document */
static void
doc_msg(
	GString        *in,
	gint            id,
	const gchar    *method,
	const gchar    *uri,
	const gchar    *extra
){
	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"%s\",\"params\":{\"textDocument\":{\"uri\":\"%s\"}%s}}",
		id, method, uri, extra != NULL ? extra : "");
}

static void
end_msgs(
	GString        *in
){
	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":9999,\"method\":\"shutdown\"}");
	msg(in, "{\"jsonrpc\":\"2.0\",\"method\":\"exit\"}");
}

/* the 0-based line and byte column of the `nth` (0-based) `needle` in text, plus `delta` */
static void
pos_of(
	const gchar    *text,
	const gchar    *needle,
	gint            nth,
	gint            delta,
	gint           *line,
	gint           *col
){
	const gchar *p = text;
	const gchar *q;
	gint l = 0;

	for (;;) {
		p = strstr(p, needle);
		g_assert_nonnull(p);
		if (nth-- == 0)
			break;
		p++;
	}
	p += delta;
	for (q = text; q < p; q++) {
		if (*q == '\n')
			l++;
	}
	q = p;
	while (q > text && q[-1] != '\n')
		q--;
	*line = l;
	*col = (gint)(p - q);
}

/* run the server on a session with more environment (NAME=VALUE, NULL-terminated); returns stdout (status checked: 0) */
static gchar *
run_session_env(
	GString            *in,
	const gchar        *dir,
	const gchar        *progress_ms,
	const gchar *const *extra
){
	const TlwCompiler *list;
	guint n;
	g_autofree gchar *cache = g_build_filename(dir, "cache", NULL);
	g_autofree gchar *cache_env = g_strdup_printf("XDG_CACHE_HOME=%s", cache);
	g_autofree gchar *prog_env = g_strdup_printf("TALLOW_LSP_PROGRESS_MS=%s", progress_ms != NULL ? progress_ms : "100000");
	g_autoptr(GPtrArray) argv = g_ptr_array_new();
	TlwRun r;
	gchar *out;

	list = tlw_test_compilers(&n);
	g_assert_cmpuint(n, >, 0);
	g_ptr_array_add(argv, (gpointer)"env");
	g_ptr_array_add(argv, cache_env);
	g_ptr_array_add(argv, prog_env);
	for (; extra != NULL && *extra != NULL; extra++)
		g_ptr_array_add(argv, (gpointer)*extra);
	g_ptr_array_add(argv, (gpointer)list[0].path);
	g_ptr_array_add(argv, (gpointer)"lsp");
	g_ptr_array_add(argv, NULL);
	tlw_test_run((const gchar * const *)argv->pdata, dir, in->str, 300, &r);
	if (r.status != 0)
		g_error("tallow lsp exited %d\nstderr:\n%s\nstdout:\n%s", r.status, r.err, r.out);
	out = g_strdup(r.out);
	tlw_run_clear(&r);
	return out;
}

/* run the server on a session; returns stdout (status checked: 0) */
static gchar *
run_session(
	GString        *in,
	const gchar    *dir,
	const gchar    *progress_ms
){
	return run_session_env(in, dir, progress_ms, NULL);
}

/* the framed messages of the output, in order */
static GPtrArray *
frames(
	const gchar    *out
){
	GPtrArray *a = g_ptr_array_new_with_free_func(g_free);
	const gchar *p = out;

	while ((p = strstr(p, "Content-Length: ")) != NULL) {
		gulong len = strtoul(p + 16, NULL, 10);
		const gchar *body = strstr(p, "\r\n\r\n");

		g_assert_nonnull(body);
		body += 4;
		g_ptr_array_add(a, g_strndup(body, len));
		p = body + len;
	}
	return a;
}

/* the reply to request `id` (the test fails when there is none) */
static gchar *
reply_to(
	const gchar    *out,
	gint            id
){
	g_autoptr(GPtrArray) fs = frames(out);
	g_autofree gchar *a = g_strdup_printf("\"id\":%d,\"result\"", id);
	g_autofree gchar *b = g_strdup_printf("\"id\":%d,\"error\"", id);
	guint i;

	for (i = 0; i < fs->len; i++) {
		const gchar *f = g_ptr_array_index(fs, i);

		if (strstr(f, a) != NULL || strstr(f, b) != NULL)
			return g_strdup(f);
	}
	g_error("no reply to request %d in:\n%s", id, out);
	return NULL;
}

static void
has(
	const gchar    *hay,
	const gchar    *needle
){
	if (strstr(hay, needle) == NULL)
		g_error("expected `%s` in:\n%s", needle, hay);
}

static void
lacks(
	const gchar    *hay,
	const gchar    *needle
){
	if (strstr(hay, needle) != NULL)
		g_error("did not expect `%s` in:\n%s", needle, hay);
}

/* how often `needle` occurs */
static guint
count(
	const gchar    *hay,
	const gchar    *needle
){
	guint n = 0;
	const gchar *p = hay;

	while ((p = strstr(p, needle)) != NULL) {
		n++;
		p++;
	}
	return n;
}

/* is there a tallow to test (TLW_TALLOW)? skips the test when not */
static gboolean
have_tallow(
	void
){
	guint n;

	(void)tlw_test_compilers(&n);
	if (n == 0)
		g_test_skip("TLW_TALLOW is not set");
	return n > 0;
}

/* ---- tests ---- */

/*
 * test_lsp_lifecycle:
 *
 * initialize advertises every implemented capability and utf-8 positions
 * when offered (utf-16 otherwise); unknown methods, malformed JSON,
 * responses from the client, requests after shutdown; the exit status.
 */
static void
test_lsp_lifecycle(
	void
){
	Ws ws;
	g_autoptr(GString) in = g_string_new(NULL);
	g_autofree gchar *out = NULL;
	g_autofree gchar *r = NULL;
	const gchar *caps[] = { "\"hoverProvider\":true", "\"definitionProvider\":true", "\"declarationProvider\":true", "\"typeDefinitionProvider\":true",
		"\"implementationProvider\":true", "\"referencesProvider\":true", "\"documentHighlightProvider\":true",
		"\"documentSymbolProvider\":true", "\"workspaceSymbolProvider\":true", "\"completionProvider\"", "\"resolveProvider\":true",
		"\"signatureHelpProvider\"", "\"documentFormattingProvider\":true", "\"documentRangeFormattingProvider\":true",
		"\"documentOnTypeFormattingProvider\"", "\"renameProvider\":{\"prepareProvider\":true}", "\"codeActionProvider\"",
		"source.organizeImports", "\"codeLensProvider\"", "\"executeCommandProvider\"", "tallow.runTest", "\"inlayHintProvider\":true",
		"\"foldingRangeProvider\":true", "\"selectionRangeProvider\":true", "\"callHierarchyProvider\":true",
		"\"typeHierarchyProvider\":true", "\"documentLinkProvider\"", "\"diagnosticProvider\"", "\"semanticTokensProvider\"",
		"\"full\":{\"delta\":true}", "\"range\":true", "\"change\":2", "\"positionEncoding\":\"utf-8\"", NULL };
	guint i;

	if (!have_tallow())
		return;
	ws_init(&ws, "lsp-lifecycle", MAIN_SRC);
	init_msg(in, &ws, TRUE, NULL);
	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"no/such\"}");
	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":");
	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":\"tallow-check-1\",\"result\":null}");
	end_msgs(in);
	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"textDocument/hover\"}");
	out = run_session(in, ws.dir, NULL);
	r = reply_to(out, 0);
	for (i = 0; caps[i] != NULL; i++)
		has(r, caps[i]);
	/* dynamic registration of the file watchers */
	has(out, "client/registerCapability");
	has(out, "**/*.tlw");
	g_free(r);
	r = reply_to(out, 1);
	has(r, "-32601");
	has(out, "-32700");
	lacks(out, "\"id\":\"tallow-check-1\",\"error\"");
	g_free(r);
	r = reply_to(out, 9999);
	has(r, "\"result\":null");
	/* exit came before the late request: it was never answered */
	lacks(out, "\"id\":3,");

	/* utf-16 when the client does not offer utf-8 */
	g_string_truncate(in, 0);
	init_msg(in, &ws, FALSE, NULL);
	end_msgs(in);
	g_free(out);
	out = run_session(in, ws.dir, NULL);
	g_free(r);
	r = reply_to(out, 0);
	has(r, "\"positionEncoding\":\"utf-16\"");
	ws_clear(&ws);
}

/*
 * test_lsp_diagnostics:
 *
 * Pull diagnostics (with codeDescription, an unchanged result id),
 * relatedInformation from the borrow checker's notes, unused locals as
 * hints tagged unnecessary, publish after the edits settle (a stale
 * version is never published), progress for the check, didClose.
 */
static void
test_lsp_diagnostics(
	void
){
	Ws ws;
	g_autoptr(GString) in = g_string_new(NULL);
	g_autofree gchar *out = NULL;
	g_autofree gchar *r = NULL;
	g_autofree gchar *b_uri = NULL;
	g_autofree gchar *b_path = NULL;
	const gchar *bad = "fn main() {\n\tprint(\"${doubel(2)}\");\n}\n";
	const gchar *borrow =
		"struct User {\n\tname: own str,\n}\n\nfn main() {\n\tvar u = User { name = \"zach\".dup() };\n"
		"\tlet n = u.name;\n\tu.name = \"other\".dup();\n\tprint(n);\n}\n";
	const gchar *v2 = "fn main() {\n\tprint(\"two\");\n}\n";
	const gchar *v3 = "fn main() {\n\tlet spare = 1;\n\tprint(\"three\");\n}\n";

	if (!have_tallow())
		return;
	ws_init(&ws, "lsp-diagnostics", bad);
	b_path = g_build_filename(ws.dir, "borrow.tlw", NULL);
	g_assert_true(g_file_set_contents(b_path, borrow, -1, NULL));
	b_uri = g_filename_to_uri(b_path, NULL, NULL);
	init_msg(in, &ws, TRUE, NULL);
	open_msg(in, ws.main_uri, bad);
	doc_msg(in, 1, "textDocument/diagnostic", ws.main_uri, NULL);
	doc_msg(in, 2, "textDocument/diagnostic", ws.main_uri, ",\"previousResultId\":\"v1\"");
	open_msg(in, b_uri, borrow);
	doc_msg(in, 3, "textDocument/diagnostic", b_uri, NULL);
	change_msg(in, ws.main_uri, 2, v2);
	change_msg(in, ws.main_uri, 3, v3);
	msg(in, "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didClose\",\"params\":{\"textDocument\":{\"uri\":\"%s\"}}}", b_uri);
	end_msgs(in);
	out = run_session(in, ws.dir, "0");
	r = reply_to(out, 1);
	has(r, "\"kind\":\"full\"");
	has(r, "\"code\":\"E0301\"");
	has(r, "\"resultId\":\"v1\"");
	has(r, "diagnostics.org");
	g_free(r);
	r = reply_to(out, 2);
	has(r, "\"kind\":\"unchanged\"");
	g_free(r);
	r = reply_to(out, 3);
	has(r, "\"code\":\"E0613\"");
	has(r, "\"relatedInformation\"");
	has(r, "borrows `u.name` here");
	/* the latest version only, with its unused local */
	lacks(out, "\"version\":2,");
	has(out, "\"version\":3,\"diagnostics\":[{");
	has(out, "\"tags\":[1]");
	has(out, "`spare` is never used");
	/* progress around the check */
	has(out, "window/workDoneProgress/create");
	has(out, "\"kind\":\"begin\"");
	has(out, "\"kind\":\"end\"");
	/* didClose clears */
	has(out, "\"diagnostics\":[]");
	ws_clear(&ws);
}

/*
 * test_lsp_sync:
 *
 * Incremental changes (ranges), UTF-16 positions converted to bytes and
 * back, and $/cancelRequest of a queued request.
 */
static void
test_lsp_sync(
	void
){
	Ws ws;
	g_autoptr(GString) in = g_string_new(NULL);
	g_autofree gchar *out = NULL;
	g_autofree gchar *r = NULL;
	const gchar *src = "fn main() {\n\tlet s = \"\xc3\xa9\xf0\x9f\x98\x80\"; let count = s.len();\n\tprint(\"${count}\");\n}\n";

	if (!have_tallow())
		return;
	ws_init(&ws, "lsp-sync", src);
	init_msg(in, &ws, FALSE, NULL);
	open_msg(in, ws.main_uri, src);
	/* `count` is at byte 23 of line 1, UTF-16 column 20 (é is 2 bytes and 1 unit, the emoji 4 bytes and 2 units) */
	at_msg(in, 1, "textDocument/hover", ws.main_uri, 1, 23, NULL);
	at_msg(in, 2, "textDocument/definition", ws.main_uri, 2, 11, NULL);
	/* insert a parameter-less helper call by a range edit, then ask about it */
	msg(in, "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didChange\",\"params\":{\"textDocument\":{\"uri\":\"%s\",\"version\":2},"
		"\"contentChanges\":[{\"range\":{\"start\":{\"line\":3,\"character\":1},\"end\":{\"line\":3,\"character\":1}},\"text\":\"\\n\\nfn seven() -> i64 {\\n\\treturn 7;\\n}\"},"
		"{\"range\":{\"start\":{\"line\":2,\"character\":1},\"end\":{\"line\":2,\"character\":6}},\"text\":\"seven(); print\"}]}}", ws.main_uri);
	at_msg(in, 3, "textDocument/hover", ws.main_uri, 2, 2, NULL);
	msg(in, "{\"jsonrpc\":\"2.0\",\"method\":\"$/cancelRequest\",\"params\":{\"id\":4}}");
	at_msg(in, 4, "textDocument/hover", ws.main_uri, 2, 2, NULL);
	end_msgs(in);
	out = run_session(in, ws.dir, NULL);
	r = reply_to(out, 1);
	has(r, "(let) count: i64");
	g_free(r);
	r = reply_to(out, 2);
	has(r, "\"start\":{\"line\":1,\"character\":20}");
	has(r, "\"end\":{\"line\":1,\"character\":25}");
	g_free(r);
	r = reply_to(out, 3);
	has(r, "fn seven() -> i64");
	g_free(r);
	r = reply_to(out, 4);
	has(r, "-32800");
	ws_clear(&ws);
}

/*
 * test_lsp_completion:
 *
 * Member access on a struct (fields and methods, with types), on a str,
 * on a module; locals in nested scopes; completion inside a document
 * with a syntax error mid-edit; snippets; completionItem/resolve with
 * the doc comment; signature help mid-call.
 */
static void
test_lsp_completion(
	void
){
	Ws ws;
	g_autoptr(GString) in = g_string_new(NULL);
	g_autofree gchar *out = NULL;
	g_autofree gchar *r = NULL;
	g_autofree gchar *edit = NULL;
	gint l;
	gint c;

	if (!have_tallow())
		return;
	ws_init(&ws, "lsp-completion", MAIN_SRC);
	init_msg(in, &ws, TRUE, NULL);
	open_msg(in, ws.main_uri, MAIN_SRC);
	/* inside the loop: inner and i are visible */
	pos_of(MAIN_SRC, "total += inner", 0, 0, &l, &c);
	at_msg(in, 1, "textDocument/completion", ws.main_uri, l, c, NULL);
	/* after the loop: not */
	pos_of(MAIN_SRC, "\tlet c = shapes", 0, 1, &l, &c);
	at_msg(in, 2, "textDocument/completion", ws.main_uri, l, c, NULL);
	/* signature help in the middle of a call */
	pos_of(MAIN_SRC, "dist(p, p)", 0, 8, &l, &c);
	at_msg(in, 3, "textDocument/signatureHelp", ws.main_uri, l, c, NULL);
	/* mid-edit: `p.` on a line of its own does not parse */
	{
		g_auto(GStrv) parts = g_strsplit(MAIN_SRC, "\tlet c = shapes", 2);

		edit = g_strjoinv("\tp.\n\tlet c = shapes", parts);
	}
	change_msg(in, ws.main_uri, 2, edit);
	pos_of(edit, "\tp.\n", 0, 3, &l, &c);
	at_msg(in, 4, "textDocument/completion", ws.main_uri, l, c, ",\"context\":{\"triggerKind\":2,\"triggerCharacter\":\".\"}");
	/* a str and a module */
	change_msg(in, ws.main_uri, 3, MAIN_SRC);
	pos_of(MAIN_SRC, "p.name.len()", 0, 7, &l, &c);
	at_msg(in, 5, "textDocument/completion", ws.main_uri, l, c, NULL);
	pos_of(MAIN_SRC, "shapes.circle", 0, 7, &l, &c);
	at_msg(in, 6, "textDocument/completion", ws.main_uri, l, c, NULL);
	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"completionItem/resolve\",\"params\":{\"label\":\"circle\",\"data\":0}}");
	end_msgs(in);
	out = run_session(in, ws.dir, NULL);

	r = reply_to(out, 1);
	has(r, "\"label\":\"inner\"");
	has(r, "\"label\":\"i\"");
	has(r, "\"label\":\"total\",\"kind\":6,\"detail\":\"var total: i64\"");
	has(r, "\"label\":\"p\",\"kind\":6,\"detail\":\"let p: own Point\"");
	has(r, "\"label\":\"dist\",\"kind\":3,\"detail\":\"fn dist(p: Point, q: Point) -> i64\"");
	has(r, "\"label\":\"shapes\",\"kind\":9");
	has(r, "\"label\":\"match\",\"kind\":14");
	has(r, "\"label\":\"print\"");
	has(r, "\"insertTextFormat\":2");
	/* locals sort first */
	has(r, "\"sortText\":\"0_inner\"");
	g_free(r);
	r = reply_to(out, 2);
	lacks(r, "\"label\":\"inner\"");
	has(r, "\"label\":\"total\"");
	g_free(r);
	r = reply_to(out, 3);
	has(r, "\"label\":\"dist(p: Point, q: Point) -> i64\"");
	has(r, "\"activeParameter\":1");
	has(r, "the distance squared");
	g_free(r);
	r = reply_to(out, 4);
	has(r, "\"label\":\"x\",\"kind\":5,\"detail\":\"x: i64\"");
	has(r, "\"label\":\"name\",\"kind\":5,\"detail\":\"name: own str\"");
	has(r, "\"label\":\"norm\",\"kind\":2,\"detail\":\"norm() -> i64\"");
	lacks(r, "\"label\":\"main\"");
	g_free(r);
	r = reply_to(out, 5);
	has(r, "\"label\":\"len\"");
	has(r, "\"label\":\"split\"");
	has(r, "\"label\":\"dup\"");
	g_free(r);
	r = reply_to(out, 6);
	has(r, "\"label\":\"circle\",\"kind\":3");
	has(r, "\"label\":\"Circle\",\"kind\":22");
	has(r, "\"label\":\"Area\",\"kind\":8");
	g_free(r);
	r = reply_to(out, 7);
	has(r, "\"documentation\"");
	ws_clear(&ws);
}

/*
 * test_lsp_navigation:
 *
 * Hover on locals, parameters, fields (with their doc) and items (with
 * the C), definition across modules, typeDefinition, implementation,
 * references and highlights of a local, rename and prepareRename of a
 * local and of an item across files.
 */
static void
test_lsp_navigation(
	void
){
	Ws ws;
	g_autoptr(GString) in = g_string_new(NULL);
	g_autofree gchar *out = NULL;
	g_autofree gchar *r = NULL;
	gint l;
	gint c;

	if (!have_tallow())
		return;
	ws_init(&ws, "lsp-navigation", MAIN_SRC);
	init_msg(in, &ws, TRUE, NULL);
	open_msg(in, ws.main_uri, MAIN_SRC);
	pos_of(MAIN_SRC, "let dx", 0, 4, &l, &c);
	at_msg(in, 1, "textDocument/hover", ws.main_uri, l, c, NULL);
	pos_of(MAIN_SRC, "fn dist(p", 0, 8, &l, &c);
	at_msg(in, 2, "textDocument/hover", ws.main_uri, l, c, NULL);
	pos_of(MAIN_SRC, "p.x - q.x", 0, 2, &l, &c);
	at_msg(in, 3, "textDocument/hover", ws.main_uri, l, c, NULL);
	pos_of(MAIN_SRC, "twice(total)", 0, 1, &l, &c);
	at_msg(in, 4, "textDocument/hover", ws.main_uri, l, c, NULL);
	pos_of(MAIN_SRC, "shapes.circle", 0, 8, &l, &c);
	at_msg(in, 5, "textDocument/definition", ws.main_uri, l, c, NULL);
	pos_of(MAIN_SRC, "let c = ", 0, 4, &l, &c);
	at_msg(in, 6, "textDocument/typeDefinition", ws.main_uri, l, c, NULL);
	pos_of(MAIN_SRC, "c.area()", 0, 3, &l, &c);
	at_msg(in, 7, "textDocument/implementation", ws.main_uri, l, c, NULL);
	pos_of(MAIN_SRC, "let dx", 0, 4, &l, &c);
	at_msg(in, 8, "textDocument/references", ws.main_uri, l, c, ",\"context\":{\"includeDeclaration\":true}");
	at_msg(in, 9, "textDocument/documentHighlight", ws.main_uri, l, c, NULL);
	at_msg(in, 10, "textDocument/prepareRename", ws.main_uri, l, c, NULL);
	at_msg(in, 11, "textDocument/rename", ws.main_uri, l, c, ",\"newName\":\"ddx\"");
	pos_of(MAIN_SRC, "shapes.circle", 0, 8, &l, &c);
	at_msg(in, 12, "textDocument/rename", ws.main_uri, l, c, ",\"newName\":\"make_circle\"");
	at_msg(in, 13, "textDocument/rename", ws.main_uri, l, c, ",\"newName\":\"not valid\"");
	pos_of(MAIN_SRC, "print(", 0, 1, &l, &c);
	at_msg(in, 14, "textDocument/prepareRename", ws.main_uri, l, c, NULL);
	pos_of(MAIN_SRC, "p.x - q.x", 0, 2, &l, &c);
	at_msg(in, 15, "textDocument/definition", ws.main_uri, l, c, NULL);
	end_msgs(in);
	out = run_session(in, ws.dir, NULL);

	r = reply_to(out, 1);
	has(r, "(let) dx: i64");
	g_free(r);
	r = reply_to(out, 2);
	has(r, "(param) p: borrow Point");
	g_free(r);
	r = reply_to(out, 3);
	has(r, "(field) Point.x: i64");
	has(r, "the x coordinate");
	g_free(r);
	r = reply_to(out, 4);
	has(r, "fn twice(n: i64) -> i64");
	has(r, "```c");
	g_free(r);
	r = reply_to(out, 5);
	has(r, "lib/shapes.tlw");
	has(r, "\"line\":23");
	g_free(r);
	r = reply_to(out, 6);
	has(r, "lib/shapes.tlw");
	has(r, "\"start\":{\"line\":8,\"character\":7}");
	g_free(r);
	r = reply_to(out, 7);
	has(r, "lib/shapes.tlw");
	has(r, "\"start\":{\"line\":13,");
	g_free(r);
	r = reply_to(out, 8);
	g_assert_cmpuint(count(r, "\"uri\""), ==, 3);
	g_free(r);
	r = reply_to(out, 9);
	g_assert_cmpuint(count(r, "\"kind\":3"), ==, 1);
	g_assert_cmpuint(count(r, "\"kind\":2"), ==, 2);
	g_free(r);
	r = reply_to(out, 10);
	has(r, "\"placeholder\":\"dx\"");
	g_free(r);
	r = reply_to(out, 11);
	g_assert_cmpuint(count(r, "\"newText\":\"ddx\""), ==, 3);
	g_free(r);
	r = reply_to(out, 12);
	has(r, ws.main_uri);
	has(r, ws.lib_uri);
	g_assert_cmpuint(count(r, "\"newText\":\"make_circle\""), ==, 2);
	g_free(r);
	r = reply_to(out, 13);
	has(r, "-32602");
	g_free(r);
	/* the prelude's print is not ours to rename */
	r = reply_to(out, 14);
	has(r, "\"result\":null");
	g_free(r);
	r = reply_to(out, 15);
	has(r, "\"start\":{\"line\":4,\"character\":1}");
	ws_clear(&ws);
}

/*
 * test_lsp_symbols:
 *
 * documentSymbol (hierarchical), workspace/symbol, foldingRange,
 * selectionRange, documentLink, codeLens, semantic tokens full, delta
 * and range.
 */
static void
test_lsp_symbols(
	void
){
	Ws ws;
	g_autoptr(GString) in = g_string_new(NULL);
	g_autofree gchar *out = NULL;
	g_autofree gchar *r = NULL;
	gint l;
	gint c;

	if (!have_tallow())
		return;
	ws_init(&ws, "lsp-symbols", MAIN_SRC);
	init_msg(in, &ws, TRUE, NULL);
	open_msg(in, ws.main_uri, MAIN_SRC);
	open_msg(in, ws.lib_uri, LIB_SRC);
	doc_msg(in, 1, "textDocument/documentSymbol", ws.main_uri, NULL);
	doc_msg(in, 2, "textDocument/documentSymbol", ws.lib_uri, NULL);
	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"workspace/symbol\",\"params\":{\"query\":\"circ\"}}");
	doc_msg(in, 4, "textDocument/foldingRange", ws.main_uri, NULL);
	pos_of(MAIN_SRC, "total += inner", 0, 1, &l, &c);
	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":6,\"method\":\"textDocument/selectionRange\",\"params\":{\"textDocument\":{\"uri\":\"%s\"},\"positions\":[{\"line\":%d,\"character\":%d}]}}", ws.main_uri, l, c);
	doc_msg(in, 7, "textDocument/documentLink", ws.main_uri, NULL);
	doc_msg(in, 8, "textDocument/codeLens", ws.main_uri, NULL);
	doc_msg(in, 9, "textDocument/semanticTokens/full", ws.main_uri, NULL);
	change_msg(in, ws.main_uri, 2, "/* changed */\n" "fn main() {\n\tlet n = 1;\n\tprint(\"${n}\");\n}\n");
	doc_msg(in, 10, "textDocument/semanticTokens/full/delta", ws.main_uri, ",\"previousResultId\":\"1\"");
	doc_msg(in, 11, "textDocument/semanticTokens/range", ws.main_uri, ",\"range\":{\"start\":{\"line\":2,\"character\":0},\"end\":{\"line\":3,\"character\":0}}");
	end_msgs(in);
	out = run_session(in, ws.dir, NULL);

	r = reply_to(out, 1);
	has(r, "\"name\":\"Point\",\"detail\":\"\",\"kind\":23");
	has(r, "\"name\":\"x\",\"detail\":\"i64\",\"kind\":8");
	has(r, "\"name\":\"dist\",\"detail\":\"(p: Point, q: Point) -> i64\",\"kind\":12");
	has(r, "\"name\":\"test \\\"twice doubles\\\"\"");
	g_free(r);
	r = reply_to(out, 2);
	has(r, "\"name\":\"Area\",\"detail\":\"\",\"kind\":11");
	has(r, "\"name\":\"area\"");
	has(r, "\"name\":\"Shape\",\"detail\":\"\",\"kind\":10");
	has(r, "\"name\":\"Round\"");
	has(r, "\"kind\":19");
	g_free(r);
	r = reply_to(out, 3);
	has(r, "\"name\":\"Circle\",\"kind\":23");
	has(r, "\"name\":\"circle\",\"kind\":12");
	has(r, "lib/shapes.tlw");
	g_free(r);
	r = reply_to(out, 4);
	has(r, "\"startLine\":24,\"endLine\":33");
	has(r, "\"startLine\":27,\"endLine\":30");
	has(r, "\"kind\":\"comment\"");
	g_free(r);
	r = reply_to(out, 6);
	g_assert_cmpuint(count(r, "\"parent\""), >=, 4);
	g_free(r);
	r = reply_to(out, 7);
	has(r, "\"target\":\"");
	has(r, "lib/shapes.tlw");
	g_free(r);
	r = reply_to(out, 8);
	has(r, "\"command\":\"tallow.run\"");
	has(r, "\"command\":\"tallow.runTest\"");
	has(r, "/main/twice doubles");
	g_free(r);
	r = reply_to(out, 9);
	has(r, "\"resultId\":\"1\"");
	/* `import` is a keyword (type 11) at 0:0, 6 bytes */
	has(r, "\"data\":[0,0,6,11,0,");
	g_free(r);
	r = reply_to(out, 10);
	/* the old and new arrays share their first two numbers (0, 0) */
	has(r, "\"edits\":[{\"start\":2,");
	g_free(r);
	r = reply_to(out, 11);
	/* line 2 `let n = 1;`: let (keyword), n (variable, declaration+readonly), 1 (number) */
	has(r, "\"data\":[2,1,3,11,0,0,4,1,9,3,0,4,1,13,0]");
	ws_clear(&ws);
}

/*
 * test_lsp_hierarchy:
 *
 * Call hierarchy (incoming and outgoing) and type hierarchy (an iface
 * and the struct implementing it).
 */
static void
test_lsp_hierarchy(
	void
){
	Ws ws;
	g_autoptr(GString) in = g_string_new(NULL);
	g_autofree gchar *out = NULL;
	g_autofree gchar *r = NULL;
	g_autofree gchar *data = NULL;
	gint l;
	gint c;

	if (!have_tallow())
		return;
	ws_init(&ws, "lsp-hierarchy", MAIN_SRC);
	init_msg(in, &ws, TRUE, NULL);
	open_msg(in, ws.main_uri, MAIN_SRC);
	open_msg(in, ws.lib_uri, LIB_SRC);
	pos_of(MAIN_SRC, "fn dist", 0, 3, &l, &c);
	at_msg(in, 1, "textDocument/prepareCallHierarchy", ws.main_uri, l, c, NULL);
	data = g_strdup_printf("{\"uri\":\"%s\",\"module\":\"\",\"name\":\"dist\"}", ws.main_uri);
	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"callHierarchy/incomingCalls\",\"params\":{\"item\":{\"name\":\"dist\",\"data\":%s}}}", data);
	g_free(data);
	data = g_strdup_printf("{\"uri\":\"%s\",\"module\":\"\",\"name\":\"main\"}", ws.main_uri);
	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"callHierarchy/outgoingCalls\",\"params\":{\"item\":{\"name\":\"main\",\"data\":%s}}}", data);
	pos_of(LIB_SRC, "iface Area", 0, 6, &l, &c);
	at_msg(in, 4, "textDocument/prepareTypeHierarchy", ws.lib_uri, l, c, NULL);
	g_free(data);
	data = g_strdup_printf("{\"uri\":\"%s\",\"module\":\"\",\"name\":\"Area\"}", ws.lib_uri);
	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"typeHierarchy/subtypes\",\"params\":{\"item\":{\"name\":\"Area\",\"data\":%s}}}", data);
	g_free(data);
	data = g_strdup_printf("{\"uri\":\"%s\",\"module\":\"\",\"name\":\"Circle\"}", ws.lib_uri);
	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":6,\"method\":\"typeHierarchy/supertypes\",\"params\":{\"item\":{\"name\":\"Circle\",\"data\":%s}}}", data);
	pos_of(LIB_SRC, "iface Area", 0, 6, &l, &c);
	at_msg(in, 7, "textDocument/implementation", ws.lib_uri, l, c, NULL);
	pos_of(LIB_SRC, "fn area(self) -> f64;", 0, 3, &l, &c);
	at_msg(in, 8, "textDocument/implementation", ws.lib_uri, l, c, NULL);
	end_msgs(in);
	out = run_session(in, ws.dir, NULL);

	r = reply_to(out, 1);
	has(r, "\"name\":\"dist\",\"kind\":12");
	g_free(r);
	r = reply_to(out, 2);
	has(r, "\"from\":{\"name\":\"point_norm\"");
	has(r, "\"from\":{\"name\":\"main\"");
	g_free(r);
	r = reply_to(out, 3);
	has(r, "\"to\":{\"name\":\"dist\"");
	has(r, "\"to\":{\"name\":\"twice\"");
	has(r, "\"to\":{\"name\":\"circle\"");
	g_free(r);
	r = reply_to(out, 4);
	has(r, "\"name\":\"Area\",\"kind\":11");
	g_free(r);
	r = reply_to(out, 5);
	has(r, "\"name\":\"Circle\"");
	g_free(r);
	r = reply_to(out, 6);
	has(r, "\"name\":\"Area\"");
	g_free(r);
	r = reply_to(out, 7);
	has(r, "\"start\":{\"line\":12,");
	g_free(r);
	r = reply_to(out, 8);
	has(r, "\"start\":{\"line\":13,");
	ws_clear(&ws);
}

/*
 * test_lsp_actions:
 *
 * Quick fixes (.dup(), own, ?, var, pure, unsafe { }, uses, a missing
 * import), organizeImports, inlay hints (types, parameter names, turned
 * off by didChangeConfiguration), formatting of a document, a range and
 * on `}`, and a codeLens command run by workspace/executeCommand.
 */
static void
test_lsp_actions(
	void
){
	Ws ws;
	g_autoptr(GString) in = g_string_new(NULL);
	g_autofree gchar *out = NULL;
	g_autofree gchar *r = NULL;
	g_autofree gchar *diags = NULL;
	g_autofree gchar *fx_path = NULL;
	g_autofree gchar *fx_uri = NULL;
	const gchar *fx =
		"import tallow.list;\n"
		"import shapes;\n"
		"uses fs.read;\n"
		"\n"
		"pure fn helper(n: i64) -> i64 {\n"
		"\tprint(\"x\");\n"
		"\treturn n;\n"
		"}\n"
		"\n"
		"fn may() -> i64 ! GError {\n"
		"\treturn 1;\n"
		"}\n"
		"\n"
		"struct U {\n"
		"\tname: own str,\n"
		"}\n"
		"\n"
		"fn mk(s: str) -> own U {\n"
		"\treturn U { name = s };\n"
		"}\n"
		"\n"
		"fn save(path: str) ! GError {\n"
		"\twrite_file(path, \"x\")?;\n"
		"\tlet v = may()?;\n"
		"\tlet w = may();\n"
		"\tprint(\"${v} ${w}\");\n"
		"}\n"
		"\n"
		"fn main() {\n"
		"\tlet x = 1;\n"
		"\tx = 2;\n"
		"\tvar u = U { name = \"zach\".dup() };\n"
		"\tlet n = u.name;\n"
		"\tu.name = \"other\".dup();\n"
		"\tprint(\"${n} ${helper(x)} ${isqrt(16)}\");\n"
		"}\n";
	const gchar *unformatted = "fn main() {\n        print(\"a\");\n}\n";
	gint l;
	gint c;

	if (!have_tallow())
		return;
	ws_init(&ws, "lsp-actions", MAIN_SRC);
	fx_path = g_build_filename(ws.dir, "fx.tlw", NULL);
	g_assert_true(g_file_set_contents(fx_path, fx, -1, NULL));
	fx_uri = g_filename_to_uri(fx_path, NULL, NULL);

	/* first the diagnostics, to hand back in the codeAction context */
	init_msg(in, &ws, TRUE, NULL);
	open_msg(in, fx_uri, fx);
	doc_msg(in, 1, "textDocument/diagnostic", fx_uri, NULL);
	end_msgs(in);
	out = run_session(in, ws.dir, NULL);
	r = reply_to(out, 1);
	has(r, "\"code\":\"E0608\"");
	has(r, "\"code\":\"E0601\"");
	has(r, "\"code\":\"E0416\"");
	has(r, "\"code\":\"E0407\"");
	has(r, "\"code\":\"E0301\"");
	diags = g_strndup(strstr(r, "\"items\":") + 8, strlen(strstr(r, "\"items\":") + 8) - 2);

	/* the fixes for them (and a borrow and a capability error, as a client hands them back) */
	g_free(out);
	g_string_truncate(in, 0);
	init_msg(in, &ws, TRUE, NULL);
	open_msg(in, fx_uri, fx);
	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"textDocument/codeAction\",\"params\":{\"textDocument\":{\"uri\":\"%s\"},"
		"\"range\":{\"start\":{\"line\":0,\"character\":0},\"end\":{\"line\":0,\"character\":0}},\"context\":{\"diagnostics\":%s}}}", fx_uri, diags);
	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"textDocument/codeAction\",\"params\":{\"textDocument\":{\"uri\":\"%s\"},"
		"\"range\":{\"start\":{\"line\":33,\"character\":2},\"end\":{\"line\":33,\"character\":2}},\"context\":{\"diagnostics\":["
		"{\"range\":{\"start\":{\"line\":33,\"character\":3},\"end\":{\"line\":33,\"character\":7}},\"code\":\"E0613\",\"message\":\"cannot assign\"},"
		"{\"range\":{\"start\":{\"line\":21,\"character\":3},\"end\":{\"line\":21,\"character\":7}},\"code\":\"E1002\",\"message\":\"`save` needs `fs.write`, which it is not granted (it is granted fs.read)\"}]}}}", fx_uri);
	open_msg(in, ws.main_uri, MAIN_SRC);
	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"textDocument/codeAction\",\"params\":{\"textDocument\":{\"uri\":\"%s\"},"
		"\"range\":{\"start\":{\"line\":0,\"character\":0},\"end\":{\"line\":0,\"character\":0}},\"context\":{\"diagnostics\":[],\"only\":[\"source.organizeImports\"]}}}", fx_uri);
	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"textDocument/inlayHint\",\"params\":{\"textDocument\":{\"uri\":\"%s\"},"
		"\"range\":{\"start\":{\"line\":0,\"character\":0},\"end\":{\"line\":60,\"character\":0}}}}", ws.main_uri);
	msg(in, "{\"jsonrpc\":\"2.0\",\"method\":\"workspace/didChangeConfiguration\",\"params\":{\"settings\":{\"tallow\":{\"inlayHints\":{\"types\":false}}}}}");
	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":6,\"method\":\"textDocument/inlayHint\",\"params\":{\"textDocument\":{\"uri\":\"%s\"},"
		"\"range\":{\"start\":{\"line\":0,\"character\":0},\"end\":{\"line\":60,\"character\":0}}}}", ws.main_uri);
	{
		g_autofree gchar *fpath = g_build_filename(ws.dir, "fmt.tlw", NULL);
		g_autofree gchar *furi = g_filename_to_uri(fpath, NULL, NULL);

		g_assert_true(g_file_set_contents(fpath, unformatted, -1, NULL));
		open_msg(in, furi, unformatted);
		doc_msg(in, 7, "textDocument/formatting", furi, ",\"options\":{\"tabSize\":4,\"insertSpaces\":false}");
		doc_msg(in, 8, "textDocument/rangeFormatting", furi, ",\"range\":{\"start\":{\"line\":1,\"character\":0},\"end\":{\"line\":1,\"character\":3}},\"options\":{\"tabSize\":4,\"insertSpaces\":false}");
		at_msg(in, 9, "textDocument/onTypeFormatting", furi, 2, 1, ",\"ch\":\"}\",\"options\":{\"tabSize\":4,\"insertSpaces\":false}");
	}
	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":10,\"method\":\"workspace/executeCommand\",\"params\":{\"command\":\"tallow.runTest\",\"arguments\":[\"%s\",\"/main/twice doubles\"]}}", ws.main_uri);
	msg(in, "{\"jsonrpc\":\"2.0\",\"id\":11,\"method\":\"workspace/executeCommand\",\"params\":{\"command\":\"no.such\",\"arguments\":[]}}");
	pos_of(MAIN_SRC, "shapes.circle", 0, 7, &l, &c);
	at_msg(in, 12, "textDocument/completion", ws.main_uri, l, c, NULL);
	end_msgs(in);
	out = run_session(in, ws.dir, NULL);

	g_free(r);
	r = reply_to(out, 2);
	has(r, "Drop `pure` from `helper`");
	has(r, "Copy it: add `.dup()`");
	has(r, "Take `s` as `own`");
	has(r, "Propagate the error with `?`");
	has(r, "Declare `x` with `var`");
	has(r, "Import `tallow.math`");
	has(r, "\"newText\":\"import tallow.math;\\n\"");
	has(r, "\"newText\":\".dup()\"");
	has(r, "\"newText\":\"var\"");
	has(r, "\"isPreferred\":true");
	g_free(r);
	r = reply_to(out, 3);
	has(r, "\"newText\":\"unsafe { u.name = \\\"other\\\".dup(); }\"");
	has(r, "Grant `fs.write` to the module");
	has(r, "\"newText\":\", fs.write\"");
	g_free(r);
	r = reply_to(out, 4);
	has(r, "\"kind\":\"source.organizeImports\"");
	has(r, "\"newText\":\"import shapes;\\nimport tallow.list;\\n\"");
	g_free(r);
	r = reply_to(out, 5);
	has(r, "\"label\":\": i64\"");
	has(r, "\"label\":\"n:\",\"kind\":2");
	g_free(r);
	r = reply_to(out, 6);
	lacks(r, "\"label\":\": i64\"");
	has(r, "\"label\":\"n:\",\"kind\":2");
	g_free(r);
	r = reply_to(out, 7);
	has(r, "\"newText\":\"fn main() {\\n\\tprint(\\\"a\\\");\\n}\\n\"");
	g_free(r);
	r = reply_to(out, 8);
	has(r, "\"range\":{\"start\":{\"line\":1,\"character\":0},\"end\":{\"line\":2,\"character\":0}},\"newText\":\"\\tprint(\\\"a\\\");\\n\"");
	g_free(r);
	r = reply_to(out, 9);
	has(r, "\"newText\":\"\\tprint(\\\"a\\\");\\n\"");
	g_free(r);
	r = reply_to(out, 10);
	has(r, "\"result\":null");
	has(out, "window/showMessage");
	has(out, "twice doubles: passed");
	g_free(r);
	r = reply_to(out, 11);
	has(r, "-32602");
	g_free(r);
	r = reply_to(out, 12);
	has(r, "\"label\":\"circle\"");
	ws_clear(&ws);
}

/*
 * test_lsp_watched:
 *
 * workspace/didChangeWatchedFiles: a module edited outside the editor is
 * seen by the next request (the analysis caches are dropped).
 */
static void
test_lsp_watched(
	void
){
	Ws ws;
	g_autoptr(GString) in = g_string_new(NULL);
	g_autofree gchar *out = NULL;
	g_autofree gchar *r = NULL;
	gint l;
	gint c;

	if (!have_tallow())
		return;
	ws_init(&ws, "lsp-watched", MAIN_SRC);
	pos_of(MAIN_SRC, "shapes.circle", 0, 7, &l, &c);
	init_msg(in, &ws, TRUE, NULL);
	open_msg(in, ws.main_uri, MAIN_SRC);
	at_msg(in, 1, "textDocument/completion", ws.main_uri, l, c, NULL);
	/* executeCommand runs a program: use it to change the module on disk */
	{
		g_autofree gchar *edit_path = g_build_filename(ws.dir, "edit.tlw", NULL);
		g_autofree gchar *edit_uri = g_filename_to_uri(edit_path, NULL, NULL);
		g_autofree gchar *jp = jstr(ws.lib_path);
		g_autofree gchar *prog = g_strdup_printf(
			"fn main() -> int ! GError {\n\tlet t = read_file(%s)?;\n\twrite_file(%s, \"${t}\\nfn square_of(x: f64) -> f64 {\\n\\treturn x * x;\\n}\\n\")?;\n\treturn 0;\n}\n",
			jp, jp);

		g_assert_true(g_file_set_contents(edit_path, prog, -1, NULL));
		msg(in, "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"workspace/executeCommand\",\"params\":{\"command\":\"tallow.run\",\"arguments\":[\"%s\"]}}", edit_uri);
	}
	end_msgs(in);
	out = run_session(in, ws.dir, NULL);
	r = reply_to(out, 1);
	lacks(r, "square_of");
	has(out, "edit.tlw: finished");
	g_free(r);

	/* now the file has changed: a session that is told so sees it */
	g_string_truncate(in, 0);
	init_msg(in, &ws, TRUE, NULL);
	open_msg(in, ws.main_uri, MAIN_SRC);
	at_msg(in, 1, "textDocument/completion", ws.main_uri, l, c, NULL);
	msg(in, "{\"jsonrpc\":\"2.0\",\"method\":\"workspace/didChangeWatchedFiles\",\"params\":{\"changes\":[{\"uri\":\"%s\",\"type\":2}]}}", ws.lib_uri);
	at_msg(in, 2, "textDocument/completion", ws.main_uri, l, c, NULL);
	end_msgs(in);
	g_free(out);
	out = run_session(in, ws.dir, NULL);
	r = reply_to(out, 2);
	has(r, "square_of");
	g_assert_true(g_file_set_contents(ws.lib_path, LIB_SRC, -1, NULL));
	ws_clear(&ws);
}

/*
 * test_lsp_imports:
 *
 * Completion on import and `uses` lines, read from the text (none of
 * them parses): module path segments from the include directories, the
 * document's directory and the standard library (modules and directories,
 * hidden, build and non-identifier names skipped), GIR namespaces from
 * TALLOW_GIR_PATH, `gir` after `from`, nothing after `as`, capability
 * names; `Alias.` of an import that is not on the search path answers no
 * items, logs why, and the diagnostic names the module.
 */
static void
test_lsp_imports(
	void
){
	static const gchar *IMPORTS_SRC =
		"import \n"
		"import geo.\n"
		"import geo.point as \n"
		"import Fake, \n"
		"import Fake from \n"
		"import shapes \n"
		"uses \n"
		"uses fs.read(\"/\"), fs.\n"
		"fn f() uses net, \n"
		"/* this uses \n";
	static const gchar *ALIAS_SRC =
		"import nowhere.thing as NT;\n"
		"\n"
		"fn main() {\n"
		"\tNT.\n"
		"}\n";
	Ws ws;
	g_autoptr(GString) in = g_string_new(NULL);
	g_autofree gchar *out = NULL;
	g_autofree gchar *r = NULL;
	g_autofree gchar *gir = NULL;
	g_autofree gchar *gir_env = NULL;
	const gchar *env[2] = { NULL, NULL };
	g_autofree gchar *geo = NULL;
	g_autofree gchar *f = NULL;
	gint l;
	gint c;

	if (!have_tallow())
		return;
	ws_init(&ws, "lsp-imports", MAIN_SRC);
	/* lib/geo/point.tlw, lib/geo/extra/, and entries that are not modules */
	geo = g_build_filename(ws.dir, "lib", "geo", "extra", NULL);
	g_mkdir_with_parents(geo, 0755);
	g_free(f);
	f = g_build_filename(ws.dir, "lib", "geo", "point.tlw", NULL);
	g_assert_true(g_file_set_contents(f, "module geo.point;\n", -1, NULL));
	g_free(f);
	f = g_build_filename(ws.dir, "lib", ".hidden", NULL);
	g_mkdir_with_parents(f, 0755);
	g_free(f);
	f = g_build_filename(ws.dir, "lib", "build", NULL);
	g_mkdir_with_parents(f, 0755);
	g_free(f);
	f = g_build_filename(ws.dir, "lib", "bad-name.tlw", NULL);
	g_assert_true(g_file_set_contents(f, "", -1, NULL));
	g_free(f);
	f = g_build_filename(ws.dir, "lib", "notes.txt", NULL);
	g_assert_true(g_file_set_contents(f, "", -1, NULL));
	/* GIR files: only their names are read */
	gir = g_build_filename(ws.dir, "gir", NULL);
	g_mkdir_with_parents(gir, 0755);
	g_free(f);
	f = g_build_filename(gir, "Fake-1.0.gir", NULL);
	g_assert_true(g_file_set_contents(f, "", -1, NULL));
	g_free(f);
	f = g_build_filename(gir, "Fake-2.0.gir", NULL);
	g_assert_true(g_file_set_contents(f, "", -1, NULL));
	g_free(f);
	f = g_build_filename(gir, "Other-3.0.gir", NULL);
	g_assert_true(g_file_set_contents(f, "", -1, NULL));

	init_msg(in, &ws, TRUE, NULL);
	open_msg(in, ws.main_uri, IMPORTS_SRC);
	at_msg(in, 1, "textDocument/completion", ws.main_uri, 0, 7, NULL);
	at_msg(in, 2, "textDocument/completion", ws.main_uri, 1, 11, NULL);
	at_msg(in, 3, "textDocument/completion", ws.main_uri, 2, 20, NULL);
	at_msg(in, 4, "textDocument/completion", ws.main_uri, 3, 13, NULL);
	at_msg(in, 5, "textDocument/completion", ws.main_uri, 4, 17, NULL);
	at_msg(in, 6, "textDocument/completion", ws.main_uri, 5, 14, NULL);
	at_msg(in, 7, "textDocument/completion", ws.main_uri, 6, 5, NULL);
	pos_of(IMPORTS_SRC, "fs.\n", 0, 3, &l, &c);
	at_msg(in, 8, "textDocument/completion", ws.main_uri, l, c, NULL);
	pos_of(IMPORTS_SRC, "net, \n", 0, 5, &l, &c);
	at_msg(in, 9, "textDocument/completion", ws.main_uri, l, c, NULL);
	pos_of(IMPORTS_SRC, "this uses \n", 0, 10, &l, &c);
	at_msg(in, 10, "textDocument/completion", ws.main_uri, l, c, NULL);
	/* typing on: the partial segment does not change the answer */
	change_msg(in, ws.main_uri, 2, "import geo.po\n");
	at_msg(in, 11, "textDocument/completion", ws.main_uri, 0, 13, NULL);
	/* an alias of a module that is not on the search path */
	change_msg(in, ws.main_uri, 3, ALIAS_SRC);
	pos_of(ALIAS_SRC, "NT.\n", 0, 3, &l, &c);
	at_msg(in, 12, "textDocument/completion", ws.main_uri, l, c, ",\"context\":{\"triggerKind\":2,\"triggerCharacter\":\".\"}");
	end_msgs(in);
	gir_env = g_strdup_printf("TALLOW_GIR_PATH=%s", gir);
	env[0] = gir_env;
	out = run_session_env(in, ws.dir, NULL, env);

	/* `import |`: modules of lib/ and of the document's directory, std's tallow, GIR namespaces */
	r = reply_to(out, 1);
	has(r, "\"label\":\"shapes\",\"kind\":9,\"detail\":\"module shapes\"");
	has(r, "\"label\":\"geo\",\"kind\":19,\"detail\":\"modules under geo\"");
	has(r, "\"label\":\"main\",\"kind\":9");
	has(r, "\"label\":\"tallow\",\"kind\":19");
	has(r, "\"label\":\"Fake from gir\",\"kind\":9,\"detail\":\"GIR Fake-1.0, Fake-2.0\"");
	has(r, "\"label\":\"Other from gir\"");
	lacks(r, "hidden");
	lacks(r, "\"label\":\"build\"");
	lacks(r, "bad-name");
	lacks(r, "notes");
	lacks(r, "\"label\":\"match\"");
	g_assert_cmpuint(count(r, "\"label\":\"shapes\""), ==, 1);
	g_free(r);
	/* `import geo.|` */
	r = reply_to(out, 2);
	has(r, "\"label\":\"point\",\"kind\":9,\"detail\":\"module geo.point\"");
	has(r, "\"label\":\"extra\",\"kind\":19");
	lacks(r, "\"label\":\"shapes\"");
	lacks(r, "from gir");
	g_free(r);
	/* `import geo.point as |`: nothing */
	r = reply_to(out, 3);
	has(r, "\"items\":[]");
	g_free(r);
	/* `import Fake, |`: bare namespaces */
	r = reply_to(out, 4);
	has(r, "\"label\":\"Other\",\"kind\":9");
	lacks(r, "from gir");
	lacks(r, "shapes");
	g_free(r);
	/* `import Fake from |` */
	r = reply_to(out, 5);
	has(r, "\"label\":\"gir\",\"kind\":14");
	g_assert_cmpuint(count(r, "\"label\""), ==, 1);
	g_free(r);
	/* `import shapes |`: an alias */
	r = reply_to(out, 6);
	has(r, "\"label\":\"as\"");
	has(r, "\"label\":\"from\"");
	g_free(r);
	/* `uses |` */
	r = reply_to(out, 7);
	has(r, "\"label\":\"fs\",\"kind\":14");
	has(r, "\"label\":\"net.connect\"");
	has(r, "\"label\":\"sandbox(deferred)\"");
	has(r, "\"label\":\"none\"");
	lacks(r, "\"label\":\"match\"");
	g_free(r);
	/* `uses fs.read("/"), fs.|` */
	r = reply_to(out, 8);
	has(r, "\"label\":\"read\"");
	has(r, "\"label\":\"write\"");
	lacks(r, "\"label\":\"net\"");
	g_free(r);
	/* `fn f() uses net, |` */
	r = reply_to(out, 9);
	has(r, "\"label\":\"exec\"");
	g_free(r);
	/* in a comment: the usual completion */
	r = reply_to(out, 10);
	lacks(r, "\"label\":\"exec\"");
	g_free(r);
	r = reply_to(out, 11);
	has(r, "\"label\":\"point\"");
	g_free(r);
	/* `NT.` of a missing module: no items, a log message, the diagnostic */
	r = reply_to(out, 12);
	has(r, "\"items\":[]");
	has(out, "\"method\":\"window/logMessage\"");
	has(out, "`NT` is the module nowhere.thing, which is not on the search path");
	has(out, "\"code\":\"E0303\"");
	g_free(r);
	r = NULL;
	ws_clear(&ws);
}

/*
 * test_lsp_shutdown_bounded:
 *
 * A full check that does not end (TALLOW_LSP_TEST_CHECK_MS makes the
 * child sleep a minute) does not keep shutdown from answering: after
 * TALLOW_LSP_FLUSH_MS it is killed and the server exits. Before the bound
 * shutdown waited for every running check without limit.
 */
static void
test_lsp_shutdown_bounded(
	void
){
	Ws ws;
	g_autoptr(GString) in = g_string_new(NULL);
	g_autofree gchar *out = NULL;
	g_autofree gchar *r = NULL;
	static const gchar *const env[] = { "TALLOW_LSP_TEST_CHECK_MS=60000", "TALLOW_LSP_FLUSH_MS=300", NULL };
	gint64 t0;

	if (!have_tallow())
		return;
	ws_init(&ws, "lsp-shutdown", MAIN_SRC);
	init_msg(in, &ws, TRUE, NULL);
	open_msg(in, ws.main_uri, MAIN_SRC);
	at_msg(in, 1, "textDocument/hover", ws.main_uri, 0, 8, NULL);
	end_msgs(in);
	t0 = g_get_monotonic_time();
	out = run_session_env(in, ws.dir, NULL, env);
	/* the check alone would take a minute */
	g_assert_cmpint(g_get_monotonic_time() - t0, <, 20 * G_USEC_PER_SEC);
	r = reply_to(out, 9999);
	has(r, "\"result\":null");
	ws_clear(&ws);
}

/*
 * test_lsp_newtypes:
 *
 * newtypes (0.39): hover names a value's newtype, and go-to-definition,
 * references and rename find the name where it is used as a constructor
 * (the checker rewrites `Email(x)` to x, the tools must not lose it).
 */
static void
test_lsp_newtypes(
	void
){
	static const gchar *const src =
		"newtype Email = str;\n"
		"\n"
		"fn send(to: Email) {\n"
		"\tprint(\"${to}\");\n"
		"}\n"
		"\n"
		"fn main() {\n"
		"\tlet e = Email(\"a@b\".dup());\n"
		"\tsend(e);\n"
		"}\n";
	Ws ws;
	g_autoptr(GString) in = g_string_new(NULL);
	g_autofree gchar *out = NULL;
	g_autofree gchar *r = NULL;
	gint l;
	gint c;

	if (!have_tallow())
		return;
	ws_init(&ws, "lsp-newtypes", src);
	init_msg(in, &ws, TRUE, NULL);
	open_msg(in, ws.main_uri, src);
	pos_of(src, "let e", 0, 4, &l, &c);
	at_msg(in, 1, "textDocument/hover", ws.main_uri, l, c, NULL);
	pos_of(src, "= Email(", 0, 3, &l, &c);
	at_msg(in, 2, "textDocument/definition", ws.main_uri, l, c, NULL);
	at_msg(in, 3, "textDocument/hover", ws.main_uri, l, c, NULL);
	at_msg(in, 4, "textDocument/rename", ws.main_uri, l, c, ",\"newName\":\"Address\"");
	end_msgs(in);
	out = run_session(in, ws.dir, NULL);

	r = reply_to(out, 1);
	has(r, "(let) e: own Email");
	g_free(r);
	r = reply_to(out, 2);
	has(r, "\"start\":{\"line\":0,\"character\":8}");
	g_free(r);
	r = reply_to(out, 3);
	has(r, "newtype Email = str");
	g_free(r);
	r = reply_to(out, 4);
	g_assert_cmpuint(count(r, "\"newText\":\"Address\""), ==, 3);
	ws_clear(&ws);
}

/*
 * test_lsp_units:
 *
 * units of measure (0.30): hover shows a value's unit and a unit's
 * definition, and go-to-definition on a unit in a type finds its `unit`.
 */
static void
test_lsp_units(
	void
){
	static const gchar *const src =
		"unit m;\n"
		"unit s;\n"
		"unit kg;\n"
		"unit N = kg*m/s^2;\n"
		"\n"
		"fn main() {\n"
		"\tlet v = 100.0<m> / 9.58<s>;\n"
		"\tlet f: f64<N> = 80.0<kg> * 9.81<m/s^2>;\n"
		"\tprint(\"${v} ${f}\");\n"
		"}\n";
	Ws ws;
	g_autoptr(GString) in = g_string_new(NULL);
	g_autofree gchar *out = NULL;
	g_autofree gchar *r = NULL;
	gint l;
	gint c;

	if (!have_tallow())
		return;
	ws_init(&ws, "lsp-units", src);
	init_msg(in, &ws, TRUE, NULL);
	open_msg(in, ws.main_uri, src);
	pos_of(src, "let v", 0, 4, &l, &c);
	at_msg(in, 1, "textDocument/hover", ws.main_uri, l, c, NULL);
	pos_of(src, "f64<N>", 0, 4, &l, &c);
	at_msg(in, 2, "textDocument/hover", ws.main_uri, l, c, NULL);
	at_msg(in, 3, "textDocument/definition", ws.main_uri, l, c, NULL);
	pos_of(src, "let f", 0, 4, &l, &c);
	at_msg(in, 4, "textDocument/hover", ws.main_uri, l, c, NULL);
	end_msgs(in);
	out = run_session(in, ws.dir, NULL);

	r = reply_to(out, 1);
	has(r, "(let) v: f64<m/s>");
	g_free(r);
	r = reply_to(out, 2);
	has(r, "unit N = kg*m/s^2");
	g_free(r);
	r = reply_to(out, 3);
	has(r, "\"start\":{\"line\":3,\"character\":5}");
	g_free(r);
	r = reply_to(out, 4);
	has(r, "(let) f: f64<kg*m/s^2>");
	ws_clear(&ws);
}

/*
 * test_lsp_alias_variants:
 *
 * Variants of a sum in a module imported with `as`: construction, a
 * pattern and `is` through the alias check cleanly, go to the variant in
 * the module and hover; completion after the alias offers the variants.
 */
static void
test_lsp_alias_variants(
	void
){
	const gchar *src =
		"import shapes as sh;\n"
		"\n"
		"fn side(s: sh.Shape) -> f64 {\n"
		"\treturn match s {\n"
		"\t\tsh.Square { side } => side,\n"
		"\t\tsh.Round { radius } => radius,\n"
		"\t};\n"
		"}\n"
		"\n"
		"fn main() {\n"
		"\tlet a = sh.Square { side = 2.0 };\n"
		"\tprint(\"${side(a)} ${a is sh.Round}\");\n"
		"}\n";
	Ws ws;
	g_autoptr(GString) in = g_string_new(NULL);
	g_autofree gchar *out = NULL;
	g_autofree gchar *r = NULL;
	gint l;
	gint c;

	if (!have_tallow())
		return;
	ws_init(&ws, "lsp-alias-variants", src);
	init_msg(in, &ws, TRUE, NULL);
	open_msg(in, ws.main_uri, src);
	pos_of(src, "sh.Square { side = ", 0, 4, &l, &c);
	at_msg(in, 1, "textDocument/definition", ws.main_uri, l, c, NULL);
	pos_of(src, "sh.Round { radius }", 0, 4, &l, &c);
	at_msg(in, 2, "textDocument/definition", ws.main_uri, l, c, NULL);
	pos_of(src, "sh.Square { side = ", 0, 4, &l, &c);
	at_msg(in, 3, "textDocument/hover", ws.main_uri, l, c, NULL);
	/* `sh.` offers the module's variants beside its items */
	pos_of(src, "sh.Square { side = ", 0, 3, &l, &c);
	at_msg(in, 4, "textDocument/completion", ws.main_uri, l, c, NULL);
	end_msgs(in);
	out = run_session(in, ws.dir, NULL);

	/* no diagnostics: every aliased variant resolved */
	g_assert_null(strstr(out, "\"severity\":1"));
	r = reply_to(out, 1);
	has(r, "lib/shapes.tlw");
	has(r, "\"start\":{\"line\":20,");
	g_free(r);
	r = reply_to(out, 2);
	has(r, "lib/shapes.tlw");
	has(r, "\"start\":{\"line\":19,");
	g_free(r);
	r = reply_to(out, 3);
	has(r, "Square");
	g_free(r);
	r = reply_to(out, 4);
	has(r, "\"label\":\"Shape\"");
	has(r, "\"label\":\"Round\",\"kind\":20,\"detail\":\"Shape.Round\"");
	has(r, "\"label\":\"Square\",\"kind\":20");
	ws_clear(&ws);
}

int
main(
	int     argc,
	char  **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/lsp/lifecycle", test_lsp_lifecycle);
	g_test_add_func("/lsp/diagnostics", test_lsp_diagnostics);
	g_test_add_func("/lsp/sync", test_lsp_sync);
	g_test_add_func("/lsp/completion", test_lsp_completion);
	g_test_add_func("/lsp/navigation", test_lsp_navigation);
	g_test_add_func("/lsp/symbols", test_lsp_symbols);
	g_test_add_func("/lsp/hierarchy", test_lsp_hierarchy);
	g_test_add_func("/lsp/actions", test_lsp_actions);
	g_test_add_func("/lsp/watched", test_lsp_watched);
	g_test_add_func("/lsp/imports", test_lsp_imports);
	g_test_add_func("/lsp/shutdown-bounded", test_lsp_shutdown_bounded);
	g_test_add_func("/lsp/units", test_lsp_units);
	g_test_add_func("/lsp/newtypes", test_lsp_newtypes);
	g_test_add_func("/lsp/alias-variants", test_lsp_alias_variants);
	return g_test_run();
}
