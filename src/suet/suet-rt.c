/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * suet-rt.c - the C side of suet: wrapping arithmetic and formatting for
 * the VM, and SuetFfi, the driver's foreign-call engine (libffi, with
 * GIR symbols resolved through libgirepository).
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <ffi.h>
#include <gmodule.h>
#include <glib-object.h>
#include <tallow-rt.h>
#ifdef SUET_HAVE_GIREPOSITORY
#include <girepository/girepository.h>
#endif
#include "suet-rt.h"
#include "suet-dispatch.h"

/* opcode numbers of suet.bc used by suet_arith (keep in sync) */
#define SUET_OP_ADD (14)
#define SUET_OP_SUB (15)
#define SUET_OP_MUL (16)
#define SUET_OP_DIV (17)
#define SUET_OP_MOD (18)
#define SUET_OP_DIVU (19)
#define SUET_OP_MODU (20)
#define SUET_OP_POWI (25)
#define SUET_OP_POWU (26)
#define SUET_OP_BAND (32)
#define SUET_OP_BOR (33)
#define SUET_OP_BXOR (34)
#define SUET_OP_SHL (35)
#define SUET_OP_SHR (36)
#define SUET_OP_SHRU (37)

#define SUET_MAX_ARGS (32)

/* ---- pure helpers ---- */

/**
 * suet_f64_bits:
 * @v: a double
 *
 * Returns: the bits of @v as an integer (how the VM stores floats)
 */
gint64
suet_f64_bits(
	gdouble     v
){
	gint64 bits;

	memcpy(&bits, &v, sizeof bits);
	return bits;
}

/**
 * suet_bits_f64:
 * @v: bits from suet_f64_bits()
 *
 * Returns: the double
 */
gdouble
suet_bits_f64(
	gint64      v
){
	gdouble d;

	memcpy(&d, &v, sizeof d);
	return d;
}

/**
 * suet_arith:
 * @op: a suet.bc integer opcode
 * @a: left operand
 * @b: right operand (never 0 for a division: the VM checks)
 *
 * Integer arithmetic that wraps like the C the native backend renders
 * (computed on unsigned words, so it is defined for every input).
 *
 * Returns: the result
 */
gint64
suet_arith(
	gint64      op,
	gint64      a,
	gint64      b
){
	guint64 ua;
	guint64 ub;

	ua = (guint64)a;
	ub = (guint64)b;
	switch (op) {
	case SUET_OP_ADD:
		return (gint64)(ua + ub);
	case SUET_OP_SUB:
		return (gint64)(ua - ub);
	case SUET_OP_MUL:
		return (gint64)(ua * ub);
	case SUET_OP_DIV:
		if (a == G_MININT64 && b == -1)
			return a;
		return a / b;
	case SUET_OP_MOD:
		if (b == -1)
			return 0;
		return a % b;
	case SUET_OP_DIVU:
		return (gint64)(ua / ub);
	case SUET_OP_MODU:
		return (gint64)(ua % ub);
	case SUET_OP_POWI:
		return tlw_pow_i64(a, b);
	case SUET_OP_POWU:
		return (gint64)tlw_pow_u64(ua, b);
	case SUET_OP_BAND:
		return (gint64)(ua & ub);
	case SUET_OP_BOR:
		return (gint64)(ua | ub);
	case SUET_OP_BXOR:
		return (gint64)(ua ^ ub);
	case SUET_OP_SHL:
		return (gint64)(ua << (ub & 63));
	case SUET_OP_SHR:
		/* arithmetic shift, as gcc does for signed values */
		if (a < 0)
			return (gint64)~(~ua >> (ub & 63));
		return (gint64)(ua >> (ub & 63));
	case SUET_OP_SHRU:
		return (gint64)(ua >> (ub & 63));
	default:
		return 0;
	}
}

/**
 * suet_cmpu:
 * @op: 0 <, 1 <=, 2 >, 3 >=
 * @a: left operand
 * @b: right operand
 *
 * Returns: the unsigned comparison
 */
gboolean
suet_cmpu(
	gint64      op,
	gint64      a,
	gint64      b
){
	guint64 ua;
	guint64 ub;

	ua = (guint64)a;
	ub = (guint64)b;
	switch (op) {
	case 0:
		return ua < ub;
	case 1:
		return ua <= ub;
	case 2:
		return ua > ub;
	default:
		return ua >= ub;
	}
}

/**
 * suet_trunc:
 * @v: a value
 * @bits: 8, 16 or 32
 * @is_signed: sign-extend (else zero-extend)
 *
 * Returns: @v wrapped to the width, as storing it in a narrower C type does
 */
gint64
suet_trunc(
	gint64      v,
	gint64      bits,
	gint64      is_signed
){
	guint64 mask;
	guint64 u;

	if (bits <= 0 || bits >= 64)
		return v;
	mask = (G_GUINT64_CONSTANT(1) << bits) - 1;
	u = (guint64)v & mask;
	if (is_signed && (u >> (bits - 1)) != 0)
		u |= ~mask;
	return (gint64)u;
}

/**
 * suet_u2f:
 * @v: an unsigned 64-bit value
 *
 * Returns: it as a double
 */
gdouble
suet_u2f(
	gint64      v
){
	return (gdouble)(guint64)v;
}

/**
 * suet_f2i:
 * @v: a double
 * @is_unsigned: convert to u64
 *
 * C's truncating conversion, saturated where C leaves it undefined.
 *
 * Returns: the integer
 */
gint64
suet_f2i(
	gdouble     v,
	gboolean    is_unsigned
){
	if (v != v)
		return 0;
	if (is_unsigned) {
		if (v <= 0.0)
			return 0;
		if (v >= 18446744073709551615.0)
			return (gint64)G_MAXUINT64;
		return (gint64)(guint64)v;
	}
	if (v <= -9223372036854775808.0)
		return G_MININT64;
	if (v >= 9223372036854775807.0)
		return G_MAXINT64;
	return (gint64)v;
}

/* a parsed interpolation spec: `[<>]?0?width(.prec)?[conv]` */
typedef struct {
	gboolean left;
	gboolean zero;
	gint     width;
	gint     prec;
	gchar    conv;
} SuetSpec;

static void
parse_spec(
	const gchar    *spec,
	SuetSpec       *out
){
	const gchar *p;

	memset(out, 0, sizeof *out);
	out->prec = -1;
	p = spec != NULL ? spec : "";
	if (*p == '<') {
		out->left = TRUE;
		p++;
	} else if (*p == '>') {
		p++;
	}
	if (*p == '0') {
		out->zero = TRUE;
		p++;
	}
	while (*p >= '0' && *p <= '9') {
		out->width = out->width * 10 + (*p - '0');
		p++;
	}
	if (*p == '.') {
		p++;
		out->prec = 0;
		while (*p >= '0' && *p <= '9') {
			out->prec = out->prec * 10 + (*p - '0');
			p++;
		}
	}
	if (*p != '\0')
		out->conv = *p;
}

/* pad `text` to the spec's width; zeros go after a sign */
static gchar *
pad(
	gchar          *text,
	const SuetSpec *sp,
	gboolean        numeric
){
	gsize len;
	gsize fill;
	GString *out;
	gsize sign;

	len = strlen(text);
	if (sp->width <= 0 || len >= (gsize)sp->width)
		return text;
	fill = (gsize)sp->width - len;
	out = g_string_new(NULL);
	if (sp->left) {
		g_string_append(out, text);
		while (fill-- > 0)
			g_string_append_c(out, ' ');
	} else if (sp->zero && numeric) {
		sign = (text[0] == '-' || text[0] == '+') ? 1 : 0;
		g_string_append_len(out, text, (gssize)sign);
		while (fill-- > 0)
			g_string_append_c(out, '0');
		g_string_append(out, text + sign);
	} else {
		while (fill-- > 0)
			g_string_append_c(out, ' ');
		g_string_append(out, text);
	}
	g_free(text);
	return g_string_free(out, FALSE);
}

/* at least `prec` digits (printf's precision for integers) */
static gchar *
min_digits(
	gchar  *text,
	gint    prec
){
	gsize sign;
	gsize digits;
	GString *out;

	if (prec < 0)
		return text;
	sign = text[0] == '-' ? 1 : 0;
	digits = strlen(text) - sign;
	if (digits >= (gsize)prec)
		return text;
	out = g_string_new(NULL);
	g_string_append_len(out, text, (gssize)sign);
	while (digits++ < (gsize)prec)
		g_string_append_c(out, '0');
	g_string_append(out, text + sign);
	g_free(text);
	return g_string_free(out, FALSE);
}

/**
 * suet_fmt_int:
 * @v: the value
 * @kind: 3 i64, 4 u64, 5 a narrower signed type, 6 a narrower unsigned one
 * @spec: (nullable): the interpolation spec
 *
 * `${v:spec}` for an integer, as the native backend's printf does it.
 *
 * Returns: (transfer full): the text
 */
gchar *
suet_fmt_int(
	gint64          v,
	gint64          kind,
	const gchar    *spec
){
	SuetSpec sp;
	gchar *text;

	parse_spec(spec, &sp);
	if (sp.conv == 'x' || sp.conv == 'X' || sp.conv == 'o') {
		guint64 u;

		u = kind >= 5 ? (guint64)(guint)v : (guint64)v;
		if (sp.conv == 'x')
			text = g_strdup_printf("%" G_GINT64_MODIFIER "x", u);
		else if (sp.conv == 'X')
			text = g_strdup_printf("%" G_GINT64_MODIFIER "X", u);
		else
			text = g_strdup_printf("%" G_GINT64_MODIFIER "o", u);
	} else if (kind == 4) {
		text = g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)v);
	} else if (kind == 6) {
		text = g_strdup_printf("%u", (guint)v);
	} else if (kind == 5) {
		text = g_strdup_printf("%d", (gint)v);
	} else {
		text = g_strdup_printf("%" G_GINT64_FORMAT, v);
	}
	text = min_digits(text, sp.prec);
	return pad(text, &sp, sp.prec < 0);
}

/**
 * suet_fmt_f64:
 * @v: the value
 * @spec: (nullable): the interpolation spec (conversion e, f or g; g by default)
 *
 * Returns: (transfer full): the text
 */
gchar *
suet_fmt_f64(
	gdouble         v,
	const gchar    *spec
){
	SuetSpec sp;
	gchar *text;
	gint prec;

	parse_spec(spec, &sp);
	prec = sp.prec >= 0 ? sp.prec : 6;
	if (sp.conv == 'f')
		text = g_strdup_printf("%.*f", prec, v);
	else if (sp.conv == 'e')
		text = g_strdup_printf("%.*e", prec, v);
	else
		text = g_strdup_printf("%.*g", prec, v);
	return pad(text, &sp, TRUE);
}

/**
 * suet_fmt_str:
 * @s: the string
 * @spec: (nullable): the interpolation spec
 *
 * Returns: (transfer full): @s padded (and cut to a precision) as printf's %s
 */
gchar *
suet_fmt_str(
	const gchar    *s,
	const gchar    *spec
){
	SuetSpec sp;
	gchar *text;

	parse_spec(spec, &sp);
	if (sp.prec >= 0 && strlen(s) > (gsize)sp.prec)
		text = g_strndup(s, (gsize)sp.prec);
	else
		text = g_strdup(s);
	return pad(text, &sp, FALSE);
}

/* ---- terminal ---- */

/**
 * suet_read_line:
 * @prompt: printed first (flushed) when stdin is a terminal
 *
 * Returns: (transfer full) (nullable): the next line of stdin without its
 *   newline, or %NULL at end of input
 */
gchar *
suet_read_line(
	const gchar    *prompt
){
	GString *line;
	int ch;

	if (prompt != NULL && *prompt != '\0' && isatty(STDIN_FILENO)) {
		fputs(prompt, stdout);
		fflush(stdout);
	}
	line = g_string_new(NULL);
	while ((ch = fgetc(stdin)) != EOF) {
		if (ch == '\n')
			return g_string_free(line, FALSE);
		g_string_append_c(line, (gchar)ch);
	}
	if (line->len > 0)
		return g_string_free(line, FALSE);
	g_string_free(line, TRUE);
	return NULL;
}

/**
 * suet_stdin_is_tty:
 *
 * Returns: whether stdin is a terminal
 */
gboolean
suet_stdin_is_tty(
	void
){
	return isatty(STDIN_FILENO) ? TRUE : FALSE;
}

/**
 * suet_flush:
 *
 * Flushes stdout and stderr.
 */
void
suet_flush(
	void
){
	fflush(stdout);
	fflush(stderr);
}

/**
 * suet_abort_panic:
 * @message: what went wrong
 *
 * A Tallow panic, exactly as the native runtime reports it (and aborts).
 */
void
suet_abort_panic(
	const gchar    *message
){
	tlw_panic(message);
}

/**
 * suet_exit:
 * @code: exit status
 *
 * Flushes and exits, like `exit(code)` in a rendered program.
 */
void
suet_exit(
	gint64      code
){
	tlw_exit(code);
}

/**
 * suet_self_dir:
 *
 * Returns: (transfer full): the directory of the running executable ("" if unknown)
 */
gchar *
suet_self_dir(
	void
){
	g_autofree gchar *exe = NULL;

	exe = g_file_read_link("/proc/self/exe", NULL);
	if (exe == NULL)
		return g_strdup("");
	return g_path_get_dirname(exe);
}

/* ---- capabilities ---- */

/**
 * suet_abs_path:
 * @path: a path as a program or a `uses` list wrote it
 *
 * The path the sandbox compares: "~" and "~/x" are the home directory, a
 * relative path is taken from the working directory, and "." and ".."
 * components are removed (textually: symbolic links are not followed). An
 * empty path stays empty (a request whose path the driver cannot see).
 *
 * Returns: (transfer full): the absolute path
 */
gchar *
suet_abs_path(
	const gchar    *path
){
	g_autofree gchar *home = NULL;

	if (path == NULL || path[0] == '\0')
		return g_strdup("");
	if (path[0] == '~' && (path[1] == '\0' || path[1] == '/')) {
		home = g_build_filename(g_get_home_dir(), path + 1, NULL);
		return g_canonicalize_filename(home, NULL);
	}
	return g_canonicalize_filename(path, NULL);
}

/**
 * suet_caps_apply:
 * @caps: (element-type utf8): the program's capabilities as the runtime
 *   strings ("fs:/tmp", "net.connect:443", "exec", ...)
 *
 * Confines this process exactly as a program rendered to C confines
 * itself at the start of `main`: tlw_caps_apply() with the same set
 * (Landlock, seccomp, and its warnings on stderr when the kernel cannot
 * enforce a part). Only `tallow-suet run` calls this; a host embedding
 * libtallow-suet is never confined.
 *
 * Returns: whether the kernel enforces the filesystem paths (Landlock is
 *   active), so the driver may leave paths and ports to it
 */
gboolean
suet_caps_apply(
	GPtrArray      *caps
){
	g_autoptr(GPtrArray) v = NULL;
	guint i;

	v = g_ptr_array_new();
	for (i = 0; caps != NULL && i < caps->len; i++)
		g_ptr_array_add(v, g_ptr_array_index(caps, i));
	g_ptr_array_add(v, NULL);
	tlw_caps_apply((const gchar *const *)v->pdata);
	return tlw_caps_active() && tlw_caps_landlock_abi() >= 1;
}

/**
 * suet_caps_defer:
 * @caps: (element-type utf8): the program's capabilities as the runtime
 *   strings
 *
 * For a program that declares `uses sandbox(deferred);`: records @caps
 * with tlw_caps_defer(), as its rendered C main does, so the program's
 * sandbox_apply() confines this process with them. Only `tallow-suet run`
 * calls this.
 */
void
suet_caps_defer(
	GPtrArray      *caps
){
	g_autoptr(GPtrArray) v = NULL;
	guint i;

	v = g_ptr_array_new();
	for (i = 0; caps != NULL && i < caps->len; i++)
		g_ptr_array_add(v, g_ptr_array_index(caps, i));
	g_ptr_array_add(v, NULL);
	tlw_caps_defer((const gchar *const *)v->pdata);
}

/**
 * suet_caps_kernel:
 *
 * Returns: whether the kernel enforces filesystem paths for this process
 *   (a capability sandbox with Landlock is active), as suet_caps_apply()
 *   reports it
 */
gboolean
suet_caps_kernel(
	void
){
	return tlw_caps_active() && tlw_caps_landlock_abi() >= 1;
}

/* ---- foreign calls ---- */

/* one argument's storage */
typedef union {
	gint8    i8;
	gint16   i16;
	gint32   i32;
	gint64   i64;
	guint8   u8;
	guint16  u16;
	guint32  u32;
	guint64  u64;
	gfloat   f32;
	gdouble  f64;
	gpointer p;
} SuetSlot;

/* the largest result: a TlwOpt struct of a 64-bit value */
typedef struct {
	gboolean has;
	guint8   pad[4];
	guint64  val;
	guint64  spare[2];
} SuetRet;

struct _SuetFfi {
	/* the handle table: pointers the VM knows by index */
	GPtrArray       *handles;
	GPtrArray       *frees;
	/* cname -> function pointer */
	GHashTable      *syms;
	GHashTable      *dispatch;
	GModule         *self;
#ifdef SUET_HAVE_GIREPOSITORY
	GIRepository    *repo;
#endif
	/* the call being built */
	gint             nargs;
	ffi_type        *atypes[SUET_MAX_ARGS];
	gpointer         avalues[SUET_MAX_ARGS];
	SuetSlot         slots[SUET_MAX_ARGS];
	GPtrArray       *temps;
	GPtrArray       *temp_arrays;
	GPtrArray       *temp_garrays;
	gboolean         bad_arg;
	/* the outcome */
	GError          *error;
	GError          *call_error;
	gchar           *why;
	gchar           *ret_kind;
	SuetRet          ret;
	gint64           ret_handle;
	/* ffi struct types of the TlwOpt results */
	ffi_type         opt_types[12];
	ffi_type        *opt_elems[12][3];
};

/**
 * suet_ffi_new:
 *
 * Returns: (transfer full): a new call engine with an empty handle table
 */
SuetFfi *
suet_ffi_new(
	void
){
	SuetFfi *f;
	const SuetSym *s;

	f = g_new0(SuetFfi, 1);
	f->handles = g_ptr_array_new();
	f->frees = g_ptr_array_new();
	f->syms = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	f->dispatch = g_hash_table_new(g_str_hash, g_str_equal);
	for (s = suet_dispatch; s->name != NULL; s++)
		g_hash_table_insert(f->dispatch, (gpointer)s->name, s->fn);
	f->self = g_module_open(NULL, G_MODULE_BIND_LAZY);
	f->temps = g_ptr_array_new_with_free_func(g_free);
	f->temp_arrays = g_ptr_array_new_with_free_func((GDestroyNotify)g_ptr_array_unref);
	f->temp_garrays = g_ptr_array_new_with_free_func((GDestroyNotify)g_array_unref);
	f->ret_handle = -1;
	return f;
}

/* release one handle's pointer (if it owns it) */
static void
release_handle(
	SuetFfi    *f,
	guint       i
){
	gpointer p;
	GDestroyNotify fr;

	p = g_ptr_array_index(f->handles, i);
	fr = (GDestroyNotify)g_ptr_array_index(f->frees, i);
	if (p != NULL && fr != NULL)
		fr(p);
	g_ptr_array_index(f->handles, i) = NULL;
	g_ptr_array_index(f->frees, i) = NULL;
}

/**
 * suet_ffi_free:
 * @f: (transfer full): an engine
 *
 * Releases every handle still held, newest first, and the engine.
 */
void
suet_ffi_free(
	SuetFfi    *f
){
	guint i;

	if (f == NULL)
		return;
	for (i = f->handles->len; i > 0; i--)
		release_handle(f, i - 1);
	g_ptr_array_unref(f->handles);
	g_ptr_array_unref(f->frees);
	g_hash_table_unref(f->syms);
	g_hash_table_unref(f->dispatch);
	if (f->self != NULL)
		g_module_close(f->self);
#ifdef SUET_HAVE_GIREPOSITORY
	g_clear_object(&f->repo);
#endif
	g_ptr_array_unref(f->temps);
	g_ptr_array_unref(f->temp_arrays);
	g_ptr_array_unref(f->temp_garrays);
	g_clear_error(&f->error);
	g_clear_error(&f->call_error);
	g_free(f->why);
	g_free(f->ret_kind);
	g_free(f);
}

/**
 * suet_ffi_known:
 * @f: an engine
 * @cname: a C symbol
 *
 * Returns: whether @cname is in the generated dispatch table (the
 *   prelude, tallow.math and the runtime functions the lowering uses)
 */
gboolean
suet_ffi_known(
	SuetFfi        *f,
	const gchar    *cname
){
	return g_hash_table_contains(f->dispatch, cname);
}

#ifdef SUET_HAVE_GIREPOSITORY
static GITypelib *
require_ns(
	SuetFfi        *f,
	const gchar    *ns,
	const gchar    *version,
	GError        **error
){
	if (f->repo == NULL)
		f->repo = gi_repository_new();
	return gi_repository_require(f->repo, ns, (version != NULL && *version != '\0') ? version : NULL, 0, error);
}
#endif

/* the function pointer of `cname`: dispatch table, GIR typelib, dlsym */
static gpointer
lookup_symbol(
	SuetFfi        *f,
	const gchar    *cname,
	const gchar    *ns,
	const gchar    *version
){
	gpointer fn;

	fn = g_hash_table_lookup(f->syms, cname);
	if (fn != NULL)
		return fn;
	fn = g_hash_table_lookup(f->dispatch, cname);
#ifdef SUET_HAVE_GIREPOSITORY
	if (fn == NULL && ns != NULL && *ns != '\0') {
		GITypelib *tl;
		g_autoptr(GError) err = NULL;

		tl = require_ns(f, ns, version, &err);
		if (tl == NULL) {
			g_free(f->why);
			f->why = g_strdup_printf("cannot load the %s typelib: %s", ns, err->message);
			return NULL;
		}
		if (!gi_typelib_symbol(tl, cname, &fn))
			fn = NULL;
	}
#else
	(void)version;
	if (fn == NULL && ns != NULL && *ns != '\0') {
		g_free(f->why);
		f->why = g_strdup("suet was built without libgirepository (gobject-introspection-devel)");
		return NULL;
	}
#endif
	if (fn == NULL && f->self != NULL && !g_module_symbol(f->self, cname, &fn))
		fn = NULL;
	if (fn == NULL) {
		g_free(f->why);
		f->why = g_strdup_printf("no C symbol `%s` in the dispatch table, the GIR typelibs or the process", cname);
		return NULL;
	}
	g_hash_table_insert(f->syms, g_strdup(cname), fn);
	return fn;
}

/**
 * suet_ffi_begin:
 * @f: an engine
 *
 * Starts building a call: forgets the previous call's arguments and outcome.
 */
void
suet_ffi_begin(
	SuetFfi    *f
){
	f->nargs = 0;
	f->bad_arg = FALSE;
	g_ptr_array_set_size(f->temps, 0);
	g_ptr_array_set_size(f->temp_arrays, 0);
	g_ptr_array_set_size(f->temp_garrays, 0);
	g_clear_error(&f->call_error);
	memset(&f->ret, 0, sizeof f->ret);
	f->ret_handle = -1;
}

/* the next argument slot (NULL when there are too many) */
static SuetSlot *
next_slot(
	SuetFfi    *f,
	ffi_type   *type
){
	SuetSlot *s;

	if (f->nargs >= SUET_MAX_ARGS) {
		f->bad_arg = TRUE;
		return NULL;
	}
	s = &f->slots[f->nargs];
	memset(s, 0, sizeof *s);
	f->atypes[f->nargs] = type;
	f->avalues[f->nargs] = s;
	f->nargs++;
	return s;
}

/* the libffi type of a scalar kind ("i64", "u8", "bool", "f64", ...) */
static ffi_type *
scalar_type(
	const gchar    *kind
){
	if (strcmp(kind, "i8") == 0)
		return &ffi_type_sint8;
	if (strcmp(kind, "i16") == 0)
		return &ffi_type_sint16;
	if (strcmp(kind, "i32") == 0 || strcmp(kind, "int") == 0 || strcmp(kind, "bool") == 0)
		return &ffi_type_sint32;
	if (strcmp(kind, "u8") == 0)
		return &ffi_type_uint8;
	if (strcmp(kind, "u16") == 0)
		return &ffi_type_uint16;
	if (strcmp(kind, "u32") == 0)
		return &ffi_type_uint32;
	if (strcmp(kind, "u64") == 0)
		return &ffi_type_uint64;
	if (strcmp(kind, "f32") == 0)
		return &ffi_type_float;
	if (strcmp(kind, "f64") == 0)
		return &ffi_type_double;
	return &ffi_type_sint64;
}

/* whether a result kind is passed as a pointer (strings, arrays, handles) */
static gboolean
pointer_kind(
	const gchar    *kind
){
	static const gchar *const kinds[] = {
		"str", "ostr", "strv", "ostrv", "bytes", "obytes", "i64v", "oi64v", "h", "H", NULL
	};
	guint i;

	for (i = 0; kinds[i] != NULL; i++)
		if (strcmp(kind, kinds[i]) == 0)
			return TRUE;
	return FALSE;
}

/* a scalar a C function wrote through a pointer, as f->ret holds it:
 * integers widened to 64 bits, floats as the bits of a double */
static guint64
out_value(
	ffi_type          *t,
	const SuetSlot    *o
){
	guint64 v;
	gdouble d;

	if (t == &ffi_type_sint8)
		return (guint64)(gint64)o->i8;
	if (t == &ffi_type_sint16)
		return (guint64)(gint64)o->i16;
	if (t == &ffi_type_sint32)
		return (guint64)(gint64)o->i32;
	if (t == &ffi_type_uint8)
		return (guint64)o->u8;
	if (t == &ffi_type_uint16)
		return (guint64)o->u16;
	if (t == &ffi_type_uint32)
		return (guint64)o->u32;
	if (t == &ffi_type_float || t == &ffi_type_double) {
		d = t == &ffi_type_float ? (gdouble)o->f32 : o->f64;
		memcpy(&v, &d, sizeof v);
		return v;
	}
	return o->u64;
}

/**
 * suet_ffi_arg_int:
 * @f: an engine
 * @kind: the integer kind of the parameter
 * @v: the value
 */
void
suet_ffi_arg_int(
	SuetFfi        *f,
	const gchar    *kind,
	gint64          v
){
	ffi_type *t;
	SuetSlot *s;

	t = scalar_type(kind);
	s = next_slot(f, t);
	if (s == NULL)
		return;
	if (t == &ffi_type_sint8)
		s->i8 = (gint8)v;
	else if (t == &ffi_type_sint16)
		s->i16 = (gint16)v;
	else if (t == &ffi_type_sint32)
		s->i32 = (gint32)v;
	else if (t == &ffi_type_uint8)
		s->u8 = (guint8)v;
	else if (t == &ffi_type_uint16)
		s->u16 = (guint16)v;
	else if (t == &ffi_type_uint32)
		s->u32 = (guint32)v;
	else if (t == &ffi_type_float)
		s->f32 = (gfloat)v;
	else if (t == &ffi_type_double)
		s->f64 = (gdouble)v;
	else
		s->i64 = v;
}

/**
 * suet_ffi_arg_f64:
 * @f: an engine
 * @kind: "f64" or "f32"
 * @v: the value
 */
void
suet_ffi_arg_f64(
	SuetFfi        *f,
	const gchar    *kind,
	gdouble         v
){
	SuetSlot *s;

	if (strcmp(kind, "f32") == 0) {
		s = next_slot(f, &ffi_type_float);
		if (s != NULL)
			s->f32 = (gfloat)v;
		return;
	}
	s = next_slot(f, &ffi_type_double);
	if (s != NULL)
		s->f64 = v;
}

/**
 * suet_ffi_arg_str:
 * @f: an engine
 * @s: the string
 * @owned: the callee takes ownership (a copy is passed)
 */
void
suet_ffi_arg_str(
	SuetFfi        *f,
	const gchar    *s,
	gboolean        owned
){
	SuetSlot *slot;
	gchar *copy;

	slot = next_slot(f, &ffi_type_pointer);
	if (slot == NULL)
		return;
	copy = g_strdup(s);
	if (!owned)
		g_ptr_array_add(f->temps, copy);
	slot->p = copy;
}

/**
 * suet_ffi_arg_null:
 * @f: an engine
 *
 * A %NULL pointer (`none` for an optional parameter).
 */
void
suet_ffi_arg_null(
	SuetFfi    *f
){
	SuetSlot *slot;

	slot = next_slot(f, &ffi_type_pointer);
	if (slot != NULL)
		slot->p = NULL;
}

/**
 * suet_ffi_arg_strv:
 * @f: an engine
 * @xs: (element-type utf8): the strings
 * @owned: the callee takes the array
 *
 * A `[str]` parameter: a #GPtrArray of copies, %NULL-terminated past its
 * length like the native backend's.
 */
void
suet_ffi_arg_strv(
	SuetFfi        *f,
	GPtrArray      *xs,
	gboolean        owned
){
	SuetSlot *slot;
	GPtrArray *a;
	guint i;

	slot = next_slot(f, &ffi_type_pointer);
	if (slot == NULL)
		return;
	a = g_ptr_array_new_full(xs->len + 1, g_free);
	for (i = 0; i < xs->len; i++)
		g_ptr_array_add(a, g_strdup(g_ptr_array_index(xs, i)));
	g_ptr_array_add(a, NULL);
	g_ptr_array_set_size(a, xs->len);
	if (!owned)
		g_ptr_array_add(f->temp_arrays, a);
	slot->p = a;
}

/**
 * suet_ffi_arg_cstrv:
 * @f: an engine
 * @xs: (element-type utf8): the strings
 *
 * A `[str]` for a C `gchar **` (NULL-terminated, borrowed for the call).
 */
void
suet_ffi_arg_cstrv(
	SuetFfi    *f,
	GPtrArray  *xs
){
	SuetSlot *slot;
	GPtrArray *a;
	guint i;

	slot = next_slot(f, &ffi_type_pointer);
	if (slot == NULL)
		return;
	a = g_ptr_array_new_full(xs->len + 1, g_free);
	for (i = 0; i < xs->len; i++)
		g_ptr_array_add(a, g_strdup(g_ptr_array_index(xs, i)));
	g_ptr_array_add(a, NULL);
	g_ptr_array_add(f->temp_arrays, a);
	slot->p = a->pdata;
}

/**
 * suet_ffi_arg_bytes:
 * @f: an engine
 * @xs: (element-type gint64): the bytes, one per element
 *
 * A borrowed `[u8]` parameter (a #GArray of guint8).
 */
void
suet_ffi_arg_bytes(
	SuetFfi    *f,
	GArray     *xs
){
	SuetSlot *slot;
	GArray *a;
	guint i;

	slot = next_slot(f, &ffi_type_pointer);
	if (slot == NULL)
		return;
	a = g_array_sized_new(FALSE, FALSE, sizeof(guint8), xs->len);
	for (i = 0; i < xs->len; i++) {
		guint8 b;

		b = (guint8)g_array_index(xs, gint64, i);
		g_array_append_val(a, b);
	}
	g_ptr_array_add(f->temp_garrays, a);
	slot->p = a;
}

/**
 * suet_ffi_arg_i64v:
 * @f: an engine
 * @xs: (element-type gint64): the values
 * @owned: the callee takes the array
 */
void
suet_ffi_arg_i64v(
	SuetFfi    *f,
	GArray     *xs,
	gboolean    owned
){
	SuetSlot *slot;
	GArray *a;

	slot = next_slot(f, &ffi_type_pointer);
	if (slot == NULL)
		return;
	a = g_array_sized_new(FALSE, FALSE, sizeof(gint64), xs->len);
	g_array_append_vals(a, xs->data, xs->len);
	if (!owned)
		g_ptr_array_add(f->temp_garrays, a);
	slot->p = a;
}

/**
 * suet_ffi_arg_handle:
 * @f: an engine
 * @h: a handle number
 * @steal: the callee takes the pointer (the handle forgets it)
 *
 * Returns: %FALSE for a handle that is not (or no longer) valid
 */
gboolean
suet_ffi_arg_handle(
	SuetFfi    *f,
	gint64      h,
	gboolean    steal
){
	SuetSlot *slot;
	gpointer p;

	slot = next_slot(f, &ffi_type_pointer);
	if (slot == NULL)
		return FALSE;
	if (h < 0 || (guint64)h >= f->handles->len) {
		f->bad_arg = TRUE;
		return FALSE;
	}
	p = g_ptr_array_index(f->handles, (guint)h);
	if (p == NULL) {
		f->bad_arg = TRUE;
		return FALSE;
	}
	slot->p = p;
	if (steal) {
		g_ptr_array_index(f->handles, (guint)h) = NULL;
		g_ptr_array_index(f->frees, (guint)h) = NULL;
	}
	return TRUE;
}

/* the TlwOpt struct type for an optional scalar result kind */
static ffi_type *
opt_type(
	SuetFfi        *f,
	const gchar    *kind
){
	static const gchar *const kinds[] = { "i8", "i16", "i32", "int", "i64", "u8", "u16", "u32", "u64", "f32", "f64",
		"bool" };
	guint i;

	for (i = 0; i < G_N_ELEMENTS(kinds); i++) {
		if (strcmp(kinds[i], kind) == 0) {
			ffi_type *t;

			t = &f->opt_types[i];
			t->size = 0;
			t->alignment = 0;
			t->type = FFI_TYPE_STRUCT;
			f->opt_elems[i][0] = &ffi_type_sint32;
			f->opt_elems[i][1] = scalar_type(kind);
			f->opt_elems[i][2] = NULL;
			t->elements = f->opt_elems[i];
			return t;
		}
	}
	return NULL;
}

/* register a pointer result as a handle: its number, -1 for NULL */
static gint64
add_handle(
	SuetFfi        *f,
	gpointer        p,
	gboolean        owned,
	const gchar    *free_fn,
	gboolean        sink
){
	GDestroyNotify fr;

	if (p == NULL)
		return -1;
	fr = NULL;
	if (free_fn != NULL && strcmp(free_fn, "g_object_unref") == 0) {
		fr = g_object_unref;
		if (sink)
			g_object_ref_sink(p);
		else if (!owned)
			g_object_ref(p);
	} else if (owned && free_fn != NULL && *free_fn != '\0') {
		fr = (GDestroyNotify)lookup_symbol(f, free_fn, NULL, NULL);
	}
	g_ptr_array_add(f->handles, p);
	g_ptr_array_add(f->frees, (gpointer)fr);
	return (gint64)f->handles->len - 1;
}

/**
 * suet_ffi_call:
 * @f: an engine with the arguments added
 * @cname: the C symbol
 * @ns: the GIR namespace that holds it ("" for plain C)
 * @version: the namespace version ("" for the newest)
 * @ret: the result kind
 * @fallible: the function takes a trailing `GError **`
 * @free_fn: how to release a handle result
 * @sink: the result is a floating reference to sink
 *
 * Calls the function. A GError it reports is kept for
 * suet_ffi_failed(); the result is read with the suet_ffi_ret_* functions.
 *
 * Returns: %FALSE when the call could not be made (suet_ffi_error() says why)
 */
gboolean
suet_ffi_call(
	SuetFfi        *f,
	const gchar    *cname,
	const gchar    *ns,
	const gchar    *version,
	const gchar    *ret,
	gboolean        fallible,
	const gchar    *free_fn,
	gboolean        sink
){
	gpointer fn;
	ffi_cif cif;
	ffi_type *rtype;
	const gchar *base;
	gboolean nullable;
	gboolean is_opt_scalar;
	SuetSlot *eslot;
	SuetSlot out;
	ffi_type *otype;
	SuetRet result;

	g_free(f->ret_kind);
	f->ret_kind = g_strdup(ret);
	if (f->bad_arg) {
		g_free(f->why);
		f->why = g_strdup_printf("bad arguments for `%s` (an invalid handle, or more than %d)", cname, SUET_MAX_ARGS);
		return FALSE;
	}
	fn = lookup_symbol(f, cname, ns, version);
	if (fn == NULL)
		return FALSE;
	nullable = ret[0] == '?';
	base = nullable ? ret + 1 : ret;
	/*
	 * a fallible C function (not GIR) with a scalar result returns a
	 * gboolean and writes the value through a pointer before the
	 * `GError **`, as the rendered C calls it: `f(args, &r, &error)`
	 */
	otype = NULL;
	memset(&out, 0, sizeof out);
	if (fallible && (ns == NULL || ns[0] == '\0') && !nullable && strcmp(base, "unit") != 0 &&
	    !pointer_kind(base)) {
		SuetSlot *oslot;

		otype = scalar_type(base);
		oslot = next_slot(f, &ffi_type_pointer);
		if (oslot == NULL)
			return FALSE;
		oslot->p = &out;
	}
	if (fallible) {
		eslot = next_slot(f, &ffi_type_pointer);
		if (eslot == NULL)
			return FALSE;
		eslot->p = &f->call_error;
	}
	is_opt_scalar = FALSE;
	if (otype != NULL) {
		rtype = &ffi_type_sint32;
	} else if (strcmp(base, "unit") == 0) {
		rtype = fallible ? &ffi_type_sint32 : &ffi_type_void;
	} else if (pointer_kind(base)) {
		rtype = &ffi_type_pointer;
	} else if (nullable) {
		rtype = opt_type(f, base);
		is_opt_scalar = TRUE;
		if (rtype == NULL) {
			g_free(f->why);
			f->why = g_strdup_printf("cannot return `%s` from C", ret);
			return FALSE;
		}
	} else {
		rtype = scalar_type(base);
	}
	if (ffi_prep_cif(&cif, FFI_DEFAULT_ABI, (unsigned int)f->nargs, rtype, f->atypes) != FFI_OK) {
		g_free(f->why);
		f->why = g_strdup_printf("libffi cannot describe the call of `%s`", cname);
		return FALSE;
	}
	memset(&result, 0, sizeof result);
	ffi_call(&cif, FFI_FN(fn), &result, f->avalues);

	/* normalise the result into f->ret: integers widened, floats as doubles */
	memset(&f->ret, 0, sizeof f->ret);
	if (otype != NULL) {
		f->ret.val = out_value(otype, &out);
		f->ret.has = TRUE;
	} else if (is_opt_scalar) {
		gpointer valp;
		gsize off;

		f->ret.has = *(gboolean *)(gpointer)&result;
		off = rtype->elements[1]->alignment > 4 ? rtype->elements[1]->alignment : 4;
		valp = (guint8 *)&result + off;
		if (rtype->elements[1] == &ffi_type_double)
			memcpy(&f->ret.val, valp, sizeof(gdouble));
		else if (rtype->elements[1] == &ffi_type_float) {
			gdouble d;

			d = *(gfloat *)valp;
			memcpy(&f->ret.val, &d, sizeof d);
		} else if (rtype->elements[1] == &ffi_type_sint64 || rtype->elements[1] == &ffi_type_uint64)
			memcpy(&f->ret.val, valp, sizeof(guint64));
		else if (rtype->elements[1] == &ffi_type_sint32)
			f->ret.val = (guint64)(gint64)*(gint32 *)valp;
		else if (rtype->elements[1] == &ffi_type_uint32)
			f->ret.val = *(guint32 *)valp;
		else if (rtype->elements[1] == &ffi_type_sint16)
			f->ret.val = (guint64)(gint64)*(gint16 *)valp;
		else if (rtype->elements[1] == &ffi_type_uint16)
			f->ret.val = *(guint16 *)valp;
		else if (rtype->elements[1] == &ffi_type_sint8)
			f->ret.val = (guint64)(gint64)*(gint8 *)valp;
		else
			f->ret.val = *(guint8 *)valp;
	} else if (rtype == &ffi_type_pointer) {
		gpointer p;

		memcpy(&p, &result, sizeof p);
		f->ret.has = p != NULL;
		f->ret.val = (guint64)(gsize)p;
		if (strcmp(base, "h") == 0 || strcmp(base, "H") == 0)
			f->ret_handle = add_handle(f, p, strcmp(base, "H") == 0, free_fn, sink);
	} else if (rtype == &ffi_type_double) {
		memcpy(&f->ret.val, &result, sizeof(gdouble));
		f->ret.has = TRUE;
	} else if (rtype == &ffi_type_float) {
		gdouble d;

		d = *(gfloat *)(gpointer)&result;
		memcpy(&f->ret.val, &d, sizeof d);
		f->ret.has = TRUE;
	} else if (rtype != &ffi_type_void) {
		/* libffi widens integer results to a full register (ffi_arg) */
		ffi_sarg sv;
		ffi_arg uv;

		memcpy(&sv, &result, sizeof sv);
		memcpy(&uv, &result, sizeof uv);
		if (rtype == &ffi_type_sint64)
			memcpy(&f->ret.val, &result, sizeof(gint64));
		else if (rtype == &ffi_type_uint64)
			memcpy(&f->ret.val, &result, sizeof(guint64));
		else if (rtype == &ffi_type_sint32)
			f->ret.val = (guint64)(gint64)(gint32)sv;
		else if (rtype == &ffi_type_sint16)
			f->ret.val = (guint64)(gint64)(gint16)sv;
		else if (rtype == &ffi_type_sint8)
			f->ret.val = (guint64)(gint64)(gint8)sv;
		else if (rtype == &ffi_type_uint32)
			f->ret.val = (guint32)uv;
		else if (rtype == &ffi_type_uint16)
			f->ret.val = (guint16)uv;
		else
			f->ret.val = (guint8)uv;
		f->ret.has = TRUE;
	}
	return TRUE;
}

/**
 * suet_ffi_error:
 * @f: an engine
 *
 * Returns: (transfer none): why the last call could not be made
 */
const gchar *
suet_ffi_error(
	SuetFfi    *f
){
	return f->why != NULL ? f->why : "unknown error";
}

/**
 * suet_ffi_failed:
 * @f: an engine
 *
 * Returns: whether the last call reported a #GError
 */
gboolean
suet_ffi_failed(
	SuetFfi    *f
){
	return f->call_error != NULL;
}

/**
 * suet_ffi_err_message:
 * @f: an engine
 *
 * Returns: (transfer none): the message of the reported #GError
 */
const gchar *
suet_ffi_err_message(
	SuetFfi    *f
){
	return f->call_error != NULL ? f->call_error->message : "";
}

/**
 * suet_ffi_err_code:
 * @f: an engine
 *
 * Returns: the code of the reported #GError
 */
gint64
suet_ffi_err_code(
	SuetFfi    *f
){
	return f->call_error != NULL ? f->call_error->code : 0;
}

/**
 * suet_ffi_err_domain:
 * @f: an engine
 *
 * Returns: the domain quark of the reported #GError
 */
gint64
suet_ffi_err_domain(
	SuetFfi    *f
){
	return f->call_error != NULL ? (gint64)f->call_error->domain : 0;
}

/**
 * suet_ffi_ret_int:
 * @f: an engine
 *
 * Returns: an integer, bool or enum result (sign- or zero-extended)
 */
gint64
suet_ffi_ret_int(
	SuetFfi    *f
){
	return (gint64)f->ret.val;
}

/**
 * suet_ffi_ret_f64:
 * @f: an engine
 *
 * Returns: a float result
 */
gdouble
suet_ffi_ret_f64(
	SuetFfi    *f
){
	gdouble d;

	memcpy(&d, &f->ret.val, sizeof d);
	return d;
}

/**
 * suet_ffi_ret_has:
 * @f: an engine
 *
 * Returns: whether an optional result is present (pointers: not %NULL)
 */
gboolean
suet_ffi_ret_has(
	SuetFfi    *f
){
	return f->ret.has;
}

/* the pointer result */
static gpointer
ret_ptr(
	SuetFfi    *f
){
	return (gpointer)(gsize)f->ret.val;
}

/* the result kind without "?" */
static const gchar *
ret_base(
	SuetFfi    *f
){
	const gchar *k;

	k = f->ret_kind != NULL ? f->ret_kind : "";
	return k[0] == '?' ? k + 1 : k;
}

/**
 * suet_ffi_ret_str:
 * @f: an engine
 *
 * Returns: (transfer full) (nullable): a string result (an owned one is
 *   taken, a borrowed one copied)
 */
gchar *
suet_ffi_ret_str(
	SuetFfi    *f
){
	gchar *p;

	p = ret_ptr(f);
	if (p == NULL)
		return NULL;
	if (strcmp(ret_base(f), "ostr") == 0)
		return p;
	return g_strdup(p);
}

/**
 * suet_ffi_ret_strv:
 * @f: an engine
 *
 * Returns: (transfer full) (element-type utf8): a `[str]` result
 */
GPtrArray *
suet_ffi_ret_strv(
	SuetFfi    *f
){
	GPtrArray *src;
	GPtrArray *out;
	guint i;

	src = ret_ptr(f);
	out = g_ptr_array_new_with_free_func(g_free);
	if (src == NULL)
		return out;
	for (i = 0; i < src->len; i++)
		g_ptr_array_add(out, g_strdup(g_ptr_array_index(src, i)));
	if (strcmp(ret_base(f), "ostrv") == 0)
		g_ptr_array_unref(src);
	return out;
}

/**
 * suet_ffi_ret_ints:
 * @f: an engine
 *
 * Returns: (transfer full) (element-type gint64): a `[u8]` or `[i64]` result
 */
GArray *
suet_ffi_ret_ints(
	SuetFfi    *f
){
	GArray *src;
	GArray *out;
	const gchar *k;
	guint i;

	src = ret_ptr(f);
	k = ret_base(f);
	out = g_array_new(FALSE, FALSE, sizeof(gint64));
	if (src == NULL)
		return out;
	for (i = 0; i < src->len; i++) {
		gint64 v;

		if (strcmp(k, "bytes") == 0 || strcmp(k, "obytes") == 0)
			v = g_array_index(src, guint8, i);
		else
			v = g_array_index(src, gint64, i);
		g_array_append_val(out, v);
	}
	if (k[0] == 'o')
		g_array_unref(src);
	return out;
}

/**
 * suet_ffi_ret_handle:
 * @f: an engine
 *
 * Returns: the handle of a pointer result, -1 for %NULL
 */
gint64
suet_ffi_ret_handle(
	SuetFfi    *f
){
	return f->ret_handle;
}

/**
 * suet_ffi_handles:
 * @f: an engine
 *
 * Returns: how many handles were ever made (the next handle's number)
 */
gint64
suet_ffi_handles(
	SuetFfi    *f
){
	return (gint64)f->handles->len;
}

/**
 * suet_ffi_release_unmarked:
 * @f: an engine
 * @live: (element-type gint64): the handles the VM still refers to, then
 *   (last element) how many handles existed when it looked
 *
 * Releases every handle below that count the VM no longer refers to.
 */
void
suet_ffi_release_unmarked(
	SuetFfi    *f,
	GArray     *live
){
	g_autofree gboolean *keep = NULL;
	guint i;
	guint n;

	if (live == NULL || live->len == 0)
		return;
	n = (guint)g_array_index(live, gint64, live->len - 1);
	if (n > f->handles->len)
		n = f->handles->len;
	keep = g_new0(gboolean, n + 1);
	for (i = 0; i + 1 < live->len; i++) {
		gint64 h;

		h = g_array_index(live, gint64, i);
		if (h >= 0 && (guint64)h < n)
			keep[h] = TRUE;
	}
	for (i = 0; i < n; i++) {
		if (!keep[i] && g_ptr_array_index(f->frees, i) != NULL)
			release_handle(f, i);
	}
}

/* "DirectoryType" vs a GIR value name "directory_type": equal ignoring _ and case */
static gboolean
names_match(
	const gchar    *pascal,
	const gchar    *gir
){
	while (*pascal != '\0' || *gir != '\0') {
		if (*gir == '_' || *gir == '-') {
			gir++;
			continue;
		}
		if (*pascal == '_') {
			pascal++;
			continue;
		}
		if (g_ascii_tolower(*pascal) != g_ascii_tolower(*gir))
			return FALSE;
		pascal++;
		gir++;
	}
	return TRUE;
}

/**
 * suet_ffi_enum_lookup:
 * @f: an engine
 * @ns: GIR namespace
 * @version: its version ("" for the newest)
 * @type_name: the enum or flags type
 * @member: the member, as Tallow names it (PascalCase)
 *
 * Returns: the member's C value, or %G_MININT64 when it cannot be found
 */
gint64
suet_ffi_enum_lookup(
	SuetFfi        *f,
	const gchar    *ns,
	const gchar    *version,
	const gchar    *type_name,
	const gchar    *member
){
#ifdef SUET_HAVE_GIREPOSITORY
	GIBaseInfo *info;
	g_autoptr(GError) err = NULL;
	guint i;
	guint n;
	gint64 value;

	if (require_ns(f, ns, version, &err) == NULL)
		return G_MININT64;
	info = gi_repository_find_by_name(f->repo, ns, type_name);
	if (info == NULL)
		return G_MININT64;
	value = G_MININT64;
	if (GI_IS_ENUM_INFO(info)) {
		n = gi_enum_info_get_n_values(GI_ENUM_INFO(info));
		for (i = 0; i < n && value == G_MININT64; i++) {
			GIValueInfo *v;

			v = gi_enum_info_get_value(GI_ENUM_INFO(info), i);
			if (names_match(member, gi_base_info_get_name(GI_BASE_INFO(v))))
				value = gi_value_info_get_value(v);
			gi_base_info_unref(GI_BASE_INFO(v));
		}
	}
	gi_base_info_unref(info);
	return value;
#else
	(void)f;
	(void)ns;
	(void)version;
	(void)type_name;
	(void)member;
	return G_MININT64;
#endif
}

/* ---- GIR properties (g_object_get / g_object_set through GValues) ---- */

/* the property's spec, or NULL with a warning */
static GParamSpec *
prop_spec(
	GObject        *o,
	const gchar    *name
){
	GParamSpec *ps;

	if (!G_IS_OBJECT(o))
		return NULL;
	ps = g_object_class_find_property(G_OBJECT_GET_CLASS(o), name);
	if (ps == NULL)
		g_warning("suet: %s has no property %s", G_OBJECT_TYPE_NAME(o), name);
	return ps;
}

/* read a property into `v` (initialised to its type); FALSE when it has none */
static gboolean
prop_read(
	GObject        *o,
	const gchar    *name,
	GValue         *v
){
	GParamSpec *ps;

	ps = prop_spec(o, name);
	if (ps == NULL)
		return FALSE;
	g_value_init(v, G_PARAM_SPEC_VALUE_TYPE(ps));
	g_object_get_property(o, name, v);
	return TRUE;
}

/**
 * suet_prop_get_int:
 * @o: an object
 * @name: a property of an integer, enum or flags type
 *
 * Returns: its value
 */
gint64
suet_prop_get_int(
	GObject        *o,
	const gchar    *name
){
	GValue v = G_VALUE_INIT;
	GValue w = G_VALUE_INIT;
	gint64 out;

	if (!prop_read(o, name, &v))
		return 0;
	out = 0;
	if (G_VALUE_HOLDS_ENUM(&v))
		out = g_value_get_enum(&v);
	else if (G_VALUE_HOLDS_FLAGS(&v))
		out = (gint64)g_value_get_flags(&v);
	else {
		g_value_init(&w, G_TYPE_INT64);
		if (g_value_transform(&v, &w))
			out = g_value_get_int64(&w);
		g_value_unset(&w);
	}
	g_value_unset(&v);
	return out;
}

/**
 * suet_prop_get_bool:
 * @o: an object
 * @name: a boolean property
 *
 * Returns: its value
 */
gboolean
suet_prop_get_bool(
	GObject        *o,
	const gchar    *name
){
	GValue v = G_VALUE_INIT;
	gboolean out;

	if (!prop_read(o, name, &v))
		return FALSE;
	out = G_VALUE_HOLDS_BOOLEAN(&v) ? g_value_get_boolean(&v) : FALSE;
	g_value_unset(&v);
	return out;
}

/**
 * suet_prop_get_f64:
 * @o: an object
 * @name: a float or double property
 *
 * Returns: its value
 */
gdouble
suet_prop_get_f64(
	GObject        *o,
	const gchar    *name
){
	GValue v = G_VALUE_INIT;
	GValue w = G_VALUE_INIT;
	gdouble out;

	if (!prop_read(o, name, &v))
		return 0.0;
	out = 0.0;
	g_value_init(&w, G_TYPE_DOUBLE);
	if (g_value_transform(&v, &w))
		out = g_value_get_double(&w);
	g_value_unset(&w);
	g_value_unset(&v);
	return out;
}

/**
 * suet_prop_get_str:
 * @o: an object
 * @name: a string property
 *
 * Returns: (transfer full) (nullable): a copy of its value
 */
gchar *
suet_prop_get_str(
	GObject        *o,
	const gchar    *name
){
	GValue v = G_VALUE_INIT;
	gchar *out;

	if (!prop_read(o, name, &v))
		return NULL;
	out = G_VALUE_HOLDS_STRING(&v) ? g_value_dup_string(&v) : NULL;
	g_value_unset(&v);
	return out;
}

/**
 * suet_prop_get_obj:
 * @o: an object
 * @name: an object property
 *
 * Returns: (transfer full) (nullable): a new reference to its value
 */
GObject *
suet_prop_get_obj(
	GObject        *o,
	const gchar    *name
){
	GValue v = G_VALUE_INIT;
	GObject *out;

	if (!prop_read(o, name, &v))
		return NULL;
	out = G_VALUE_HOLDS_OBJECT(&v) ? g_value_dup_object(&v) : NULL;
	g_value_unset(&v);
	return out;
}

/* write `src` (converted to the property's type) */
static void
prop_write(
	GObject        *o,
	const gchar    *name,
	const GValue   *src
){
	GParamSpec *ps;
	GValue v = G_VALUE_INIT;
	GType t;

	ps = prop_spec(o, name);
	if (ps == NULL)
		return;
	t = G_PARAM_SPEC_VALUE_TYPE(ps);
	g_value_init(&v, t);
	if (G_TYPE_IS_ENUM(t) && G_VALUE_HOLDS_INT64(src))
		g_value_set_enum(&v, (gint)g_value_get_int64(src));
	else if (G_TYPE_IS_FLAGS(t) && G_VALUE_HOLDS_INT64(src))
		g_value_set_flags(&v, (guint)g_value_get_int64(src));
	else if (!g_value_transform(src, &v)) {
		g_warning("suet: cannot set %s.%s from a %s", G_OBJECT_TYPE_NAME(o), name, G_VALUE_TYPE_NAME(src));
		g_value_unset(&v);
		return;
	}
	g_object_set_property(o, name, &v);
	g_value_unset(&v);
}

/**
 * suet_prop_set_int:
 * @o: an object
 * @name: an integer, enum or flags property
 * @value: the value
 */
void
suet_prop_set_int(
	GObject        *o,
	const gchar    *name,
	gint64          value
){
	GValue v = G_VALUE_INIT;

	g_value_init(&v, G_TYPE_INT64);
	g_value_set_int64(&v, value);
	prop_write(o, name, &v);
	g_value_unset(&v);
}

/**
 * suet_prop_set_bool:
 * @o: an object
 * @name: a boolean property
 * @value: the value
 */
void
suet_prop_set_bool(
	GObject        *o,
	const gchar    *name,
	gboolean        value
){
	GValue v = G_VALUE_INIT;

	g_value_init(&v, G_TYPE_BOOLEAN);
	g_value_set_boolean(&v, value);
	prop_write(o, name, &v);
	g_value_unset(&v);
}

/**
 * suet_prop_set_f64:
 * @o: an object
 * @name: a float or double property
 * @value: the value
 */
void
suet_prop_set_f64(
	GObject        *o,
	const gchar    *name,
	gdouble         value
){
	GValue v = G_VALUE_INIT;

	g_value_init(&v, G_TYPE_DOUBLE);
	g_value_set_double(&v, value);
	prop_write(o, name, &v);
	g_value_unset(&v);
}

/**
 * suet_prop_set_str:
 * @o: an object
 * @name: a string property
 * @value: (nullable): the value
 */
void
suet_prop_set_str(
	GObject        *o,
	const gchar    *name,
	const gchar    *value
){
	GValue v = G_VALUE_INIT;

	g_value_init(&v, G_TYPE_STRING);
	g_value_set_string(&v, value);
	prop_write(o, name, &v);
	g_value_unset(&v);
}

/**
 * suet_prop_set_obj:
 * @o: an object
 * @name: an object property
 * @value: (nullable): the value
 */
void
suet_prop_set_obj(
	GObject        *o,
	const gchar    *name,
	GObject        *value
){
	GValue v = G_VALUE_INIT;

	g_value_init(&v, G_TYPE_OBJECT);
	g_value_set_object(&v, value);
	prop_write(o, name, &v);
	g_value_unset(&v);
}
