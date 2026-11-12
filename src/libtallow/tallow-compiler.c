/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tallow-compiler.c - TallowCompiler: the Tallow compiler as a GObject.
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 *
 * The compiling itself is Tallow code: src/compiler/libtallow/lib.tlw, rendered
 * with -H into tlwlib.c / tlwlib.h, exposes tlwlib_compile(), which runs the
 * same front end and emitter as the `tallow` command and returns a plain
 * struct (ok, C, header, report, diagnostics, packages). This file wraps it
 * in a GObject and adds loading:
 *
 *   render -> pkg-config flags -> cache key (SHA-256 of C + flags + backend)
 *          -> CACHE/KEY/module.so exists? open it
 *          -> else compile module.c to a shared object with libgccjit (an
 *             empty JIT context whose driver also compiles module.c) or a
 *             gcc subprocess, rename into place, open it
 */

#define TALLOW_COMPILATION
#include "tallow-compiler.h"
#include "tallow-private.h"
#include "tlwlib.h"

#include <errno.h>
#include <string.h>
#include <unistd.h>
#include <glib/gstdio.h>

#ifdef TALLOW_HAVE_GCCJIT
#include <libgccjit.h>
#endif

struct _TallowCompiler
{
	GObject         parent_instance;
	gchar          *std_dir;
	GPtrArray      *includes;
	gboolean        line_directives;
	gboolean        reloadable;
	TallowBackend   backend;
	gchar          *cache_dir;
	/* the last compile */
	gchar          *header;
	gchar          *report;
	GPtrArray      *diagnostics;
};

G_DEFINE_FINAL_TYPE(TallowCompiler, tallow_compiler, G_TYPE_OBJECT)
G_DEFINE_QUARK(tallow-compiler-error-quark, tallow_compiler_error)
G_DEFINE_BOXED_TYPE(TallowDiagnostic, tallow_diagnostic, tallow_diagnostic_copy, tallow_diagnostic_free)

enum
{
	PROP_0,
	PROP_STD_DIR,
	PROP_LINE_DIRECTIVES,
	PROP_RELOADABLE,
	PROP_BACKEND,
	PROP_CACHE_DIR,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

GType
tallow_backend_get_type(
	void
){
	static gsize type_id = 0;
	static const GEnumValue values[] = {
		{ TALLOW_BACKEND_AUTO, "TALLOW_BACKEND_AUTO", "auto" },
		{ TALLOW_BACKEND_GCCJIT, "TALLOW_BACKEND_GCCJIT", "gccjit" },
		{ TALLOW_BACKEND_GCC, "TALLOW_BACKEND_GCC", "gcc" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter(&type_id)) {
		GType t;

		t = g_enum_register_static(g_intern_static_string("TallowBackend"), values);
		g_once_init_leave(&type_id, t);
	}
	return (GType)type_id;
}

TallowDiagnostic *
tallow_diagnostic_copy(
	const TallowDiagnostic *self
){
	TallowDiagnostic *copy;

	g_return_val_if_fail(self != NULL, NULL);
	copy = g_new0(TallowDiagnostic, 1);
	copy->file = g_strdup(self->file);
	copy->line = self->line;
	copy->col = self->col;
	copy->code = g_strdup(self->code);
	copy->message = g_strdup(self->message);
	return copy;
}

void
tallow_diagnostic_free(
	TallowDiagnostic   *self
){
	if (self == NULL)
		return;
	g_free(self->file);
	g_free(self->code);
	g_free(self->message);
	g_free(self);
}

/* ---- default locations ---- */

/* the source tree's std when libtallow runs from it, else the installed one */
static gchar *
default_std_dir(
	void
){
	if (g_file_test(TLW_DEV_STD_DIR "/tallow/prelude.tlw", G_FILE_TEST_EXISTS))
		return g_strdup(TLW_DEV_STD_DIR);
	return g_strdup(TLW_STD_DIR);
}

static gchar *
default_cache_dir(
	void
){
	return g_build_filename(g_get_user_cache_dir(), "tallow", "jit", NULL);
}

/* ---- GObject ---- */

static void
tallow_compiler_finalize(
	GObject    *object
){
	TallowCompiler *self;

	self = TALLOW_COMPILER(object);
	g_free(self->std_dir);
	g_ptr_array_unref(self->includes);
	g_free(self->cache_dir);
	g_free(self->header);
	g_free(self->report);
	g_ptr_array_unref(self->diagnostics);
	G_OBJECT_CLASS(tallow_compiler_parent_class)->finalize(object);
}

static void
tallow_compiler_get_property(
	GObject        *object,
	guint           prop_id,
	GValue         *value,
	GParamSpec     *pspec
){
	TallowCompiler *self;

	self = TALLOW_COMPILER(object);
	switch (prop_id) {
	case PROP_STD_DIR:
		g_value_set_string(value, self->std_dir);
		break;
	case PROP_LINE_DIRECTIVES:
		g_value_set_boolean(value, self->line_directives);
		break;
	case PROP_RELOADABLE:
		g_value_set_boolean(value, self->reloadable);
		break;
	case PROP_BACKEND:
		g_value_set_enum(value, (gint)self->backend);
		break;
	case PROP_CACHE_DIR:
		g_value_set_string(value, self->cache_dir);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		break;
	}
}

static void
tallow_compiler_set_property(
	GObject        *object,
	guint           prop_id,
	const GValue   *value,
	GParamSpec     *pspec
){
	TallowCompiler *self;

	self = TALLOW_COMPILER(object);
	switch (prop_id) {
	case PROP_STD_DIR:
		tallow_compiler_set_std_dir(self, g_value_get_string(value));
		break;
	case PROP_LINE_DIRECTIVES:
		tallow_compiler_set_line_directives(self, g_value_get_boolean(value));
		break;
	case PROP_RELOADABLE:
		tallow_compiler_set_reloadable(self, g_value_get_boolean(value));
		break;
	case PROP_BACKEND:
		tallow_compiler_set_backend(self, (TallowBackend)g_value_get_enum(value));
		break;
	case PROP_CACHE_DIR:
		tallow_compiler_set_cache_dir(self, g_value_get_string(value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		break;
	}
}

static void
tallow_compiler_class_init(
	TallowCompilerClass    *klass
){
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->finalize = tallow_compiler_finalize;
	object_class->get_property = tallow_compiler_get_property;
	object_class->set_property = tallow_compiler_set_property;

	/**
	 * TallowCompiler:std-dir:
	 *
	 * The standard library directory (%NULL restores the default).
	 */
	props[PROP_STD_DIR] = g_param_spec_string("std-dir", NULL, NULL, NULL,
		(GParamFlags)(G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS));

	/**
	 * TallowCompiler:line-directives:
	 *
	 * Whether rendered C carries `#line` directives back to the source.
	 */
	props[PROP_LINE_DIRECTIVES] = g_param_spec_boolean("line-directives", NULL, NULL, TRUE,
		(GParamFlags)(G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS));

	/**
	 * TallowCompiler:reloadable:
	 *
	 * Whether renders and loads use the reloadable form, so loaded
	 * modules can be hot-reloaded (since 0.21).
	 */
	props[PROP_RELOADABLE] = g_param_spec_boolean("reloadable", NULL, NULL, FALSE,
		(GParamFlags)(G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS));

	/**
	 * TallowCompiler:backend:
	 *
	 * How loading compiles C to a shared object.
	 */
	props[PROP_BACKEND] = g_param_spec_enum("backend", NULL, NULL, TALLOW_TYPE_BACKEND, TALLOW_BACKEND_AUTO,
		(GParamFlags)(G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS));

	/**
	 * TallowCompiler:cache-dir:
	 *
	 * Where loaded modules are cached (%NULL restores
	 * `$XDG_CACHE_HOME/tallow/jit`).
	 */
	props[PROP_CACHE_DIR] = g_param_spec_string("cache-dir", NULL, NULL, NULL,
		(GParamFlags)(G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS));
	g_object_class_install_properties(object_class, N_PROPS, props);
}

static void
tallow_compiler_init(
	TallowCompiler *self
){
	self->std_dir = default_std_dir();
	self->includes = g_ptr_array_new_with_free_func(g_free);
	self->line_directives = TRUE;
	self->backend = TALLOW_BACKEND_AUTO;
	self->cache_dir = default_cache_dir();
	self->header = g_strdup("");
	self->report = g_strdup("");
	self->diagnostics = g_ptr_array_new_with_free_func((GDestroyNotify)tallow_diagnostic_free);
}

TallowCompiler *
tallow_compiler_new(
	void
){
	return (TallowCompiler *)g_object_new(TALLOW_TYPE_COMPILER, NULL);
}

/* ---- properties ---- */

const gchar *
tallow_compiler_get_std_dir(
	TallowCompiler *self
){
	g_return_val_if_fail(TALLOW_IS_COMPILER(self), NULL);
	return self->std_dir;
}

void
tallow_compiler_set_std_dir(
	TallowCompiler *self,
	const gchar    *dir
){
	g_return_if_fail(TALLOW_IS_COMPILER(self));
	g_free(self->std_dir);
	self->std_dir = dir != NULL ? g_strdup(dir) : default_std_dir();
	g_object_notify_by_pspec(G_OBJECT(self), props[PROP_STD_DIR]);
}

void
tallow_compiler_add_include_dir(
	TallowCompiler *self,
	const gchar    *dir
){
	g_return_if_fail(TALLOW_IS_COMPILER(self));
	g_return_if_fail(dir != NULL);
	g_ptr_array_add(self->includes, g_strdup(dir));
}

gboolean
tallow_compiler_get_line_directives(
	TallowCompiler *self
){
	g_return_val_if_fail(TALLOW_IS_COMPILER(self), FALSE);
	return self->line_directives;
}

void
tallow_compiler_set_line_directives(
	TallowCompiler *self,
	gboolean        line_directives
){
	g_return_if_fail(TALLOW_IS_COMPILER(self));
	line_directives = !!line_directives;
	if (self->line_directives == line_directives)
		return;
	self->line_directives = line_directives;
	g_object_notify_by_pspec(G_OBJECT(self), props[PROP_LINE_DIRECTIVES]);
}

gboolean
tallow_compiler_get_reloadable(
	TallowCompiler *self
){
	g_return_val_if_fail(TALLOW_IS_COMPILER(self), FALSE);
	return self->reloadable;
}

void
tallow_compiler_set_reloadable(
	TallowCompiler *self,
	gboolean        reloadable
){
	g_return_if_fail(TALLOW_IS_COMPILER(self));
	reloadable = !!reloadable;
	if (self->reloadable == reloadable)
		return;
	self->reloadable = reloadable;
	g_object_notify_by_pspec(G_OBJECT(self), props[PROP_RELOADABLE]);
}

TallowBackend
tallow_compiler_get_backend(
	TallowCompiler *self
){
	g_return_val_if_fail(TALLOW_IS_COMPILER(self), TALLOW_BACKEND_AUTO);
	return self->backend;
}

void
tallow_compiler_set_backend(
	TallowCompiler *self,
	TallowBackend   backend
){
	g_return_if_fail(TALLOW_IS_COMPILER(self));
	if (self->backend == backend)
		return;
	self->backend = backend;
	g_object_notify_by_pspec(G_OBJECT(self), props[PROP_BACKEND]);
}

const gchar *
tallow_compiler_get_cache_dir(
	TallowCompiler *self
){
	g_return_val_if_fail(TALLOW_IS_COMPILER(self), NULL);
	return self->cache_dir;
}

void
tallow_compiler_set_cache_dir(
	TallowCompiler *self,
	const gchar    *dir
){
	g_return_if_fail(TALLOW_IS_COMPILER(self));
	g_free(self->cache_dir);
	self->cache_dir = dir != NULL ? g_strdup(dir) : default_cache_dir();
	g_object_notify_by_pspec(G_OBJECT(self), props[PROP_CACHE_DIR]);
}

gboolean
tallow_compiler_have_gccjit(
	void
){
#ifdef TALLOW_HAVE_GCCJIT
	return TRUE;
#else
	return FALSE;
#endif
}

const gchar *
tallow_compiler_get_header(
	TallowCompiler *self
){
	g_return_val_if_fail(TALLOW_IS_COMPILER(self), NULL);
	return self->header;
}

const gchar *
tallow_compiler_get_report(
	TallowCompiler *self
){
	g_return_val_if_fail(TALLOW_IS_COMPILER(self), NULL);
	return self->report;
}

GPtrArray *
tallow_compiler_get_diagnostics(
	TallowCompiler *self
){
	g_return_val_if_fail(TALLOW_IS_COMPILER(self), NULL);
	return self->diagnostics;
}

/* ---- compiling ---- */

/*
 * One compile through the Tallow side. Records the header, the report and
 * the diagnostics on @self; on errors sets TALLOW_COMPILER_ERROR_FAILED
 * with the report as the message and returns NULL. On success returns the
 * outcome (its c_text is empty unless @render).
 */
static TlwlibOutcome_ *
run_compile(
	TallowCompiler *self,
	const gchar    *path,
	const gchar    *source,
	gboolean        render,
	gboolean        reloadable,
	GError        **error
){
	g_autoptr(TlwlibOutcome_) outcome = NULL;
	guint i;

	outcome = tlwlib_compile(path, source != NULL ? source : "", source != NULL, self->std_dir,
		self->includes, !self->line_directives, FALSE, render, reloadable);

	/* keep the diagnostics of this compile, structured and formatted */
	g_ptr_array_set_size(self->diagnostics, 0);
	for (i = 0; i < outcome->diagnostics->len; i++) {
		TlwlibDiagnostic_ *d;
		TallowDiagnostic *copy;

		d = (TlwlibDiagnostic_ *)g_ptr_array_index(outcome->diagnostics, i);
		copy = g_new0(TallowDiagnostic, 1);
		copy->file = g_strdup(d->file);
		copy->line = (gint)d->line;
		copy->col = (gint)d->col;
		copy->code = g_strdup(d->code);
		copy->message = g_strdup(d->message);
		g_ptr_array_add(self->diagnostics, copy);
	}
	g_free(self->report);
	self->report = g_strdup(outcome->report);
	if (render && outcome->ok) {
		g_free(self->header);
		self->header = g_strdup(outcome->header);
	}

	if (!outcome->ok) {
		g_set_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_FAILED,
			"%s", outcome->report[0] != '\0' ? outcome->report : "the program has errors");
		return NULL;
	}
	return (TlwlibOutcome_ *)g_steal_pointer(&outcome);
}

gboolean
tallow_compiler_check_file(
	TallowCompiler *self,
	const gchar    *path,
	GError        **error
){
	g_autoptr(TlwlibOutcome_) outcome = NULL;

	g_return_val_if_fail(TALLOW_IS_COMPILER(self), FALSE);
	g_return_val_if_fail(path != NULL, FALSE);
	outcome = run_compile(self, path, NULL, FALSE, FALSE, error);
	return outcome != NULL;
}

gboolean
tallow_compiler_check_source(
	TallowCompiler *self,
	const gchar    *path,
	const gchar    *source,
	GError        **error
){
	g_autoptr(TlwlibOutcome_) outcome = NULL;

	g_return_val_if_fail(TALLOW_IS_COMPILER(self), FALSE);
	g_return_val_if_fail(path != NULL && source != NULL, FALSE);
	outcome = run_compile(self, path, source, FALSE, FALSE, error);
	return outcome != NULL;
}

gchar *
tallow_compiler_render_file(
	TallowCompiler *self,
	const gchar    *path,
	GError        **error
){
	g_autoptr(TlwlibOutcome_) outcome = NULL;

	g_return_val_if_fail(TALLOW_IS_COMPILER(self), NULL);
	g_return_val_if_fail(path != NULL, NULL);
	outcome = run_compile(self, path, NULL, TRUE, self->reloadable, error);
	if (outcome == NULL)
		return NULL;
	return (gchar *)g_steal_pointer(&outcome->c_text);
}

gchar *
tallow_compiler_render_source(
	TallowCompiler *self,
	const gchar    *path,
	const gchar    *source,
	GError        **error
){
	g_autoptr(TlwlibOutcome_) outcome = NULL;

	g_return_val_if_fail(TALLOW_IS_COMPILER(self), NULL);
	g_return_val_if_fail(path != NULL && source != NULL, NULL);
	outcome = run_compile(self, path, source, TRUE, self->reloadable, error);
	if (outcome == NULL)
		return NULL;
	return (gchar *)g_steal_pointer(&outcome->c_text);
}

/* ---- loading ---- */

/* appends every word of `pkg-config --cflags --libs PKGS` to @flags */
static gboolean
add_pkg_flags(
	GPtrArray      *flags,
	GPtrArray      *pkgs,
	GError        **error
){
	g_autoptr(GPtrArray) argv = NULL;
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	g_auto(GStrv) words = NULL;
	gint status;
	guint i;

	argv = g_ptr_array_new();
	g_ptr_array_add(argv, (gpointer)"pkg-config");
	g_ptr_array_add(argv, (gpointer)"--cflags");
	g_ptr_array_add(argv, (gpointer)"--libs");
	for (i = 0; i < pkgs->len; i++)
		g_ptr_array_add(argv, g_ptr_array_index(pkgs, i));
	g_ptr_array_add(argv, NULL);
	if (!g_spawn_sync(NULL, (gchar **)argv->pdata, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL,
			&out, &err, &status, error))
		return FALSE;
	if (!g_spawn_check_wait_status(status, NULL)) {
		g_set_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_TOOLCHAIN,
			"pkg-config failed: %s", g_strstrip(err));
		return FALSE;
	}
	g_strstrip(out);
	if (out[0] == '\0')
		return TRUE;
	if (!g_shell_parse_argv(out, NULL, &words, error))
		return FALSE;
	for (i = 0; words[i] != NULL; i++)
		g_ptr_array_add(flags, g_strdup(words[i]));
	return TRUE;
}

/*
 * The compiler and linker words a program's shared object needs:
 * -Bsymbolic; the source tree's runtime (shared, with an rpath) when
 * libtallow runs from the tree, else tallow-rt-1.0 from pkg-config; then
 * gio and every package the program's GIR imports, async or Lua need.
 */
static GPtrArray *
build_flags(
	GPtrArray      *packages,
	GError        **error
){
	g_autoptr(GPtrArray) flags = NULL;
	g_autoptr(GPtrArray) pkgs = NULL;
	guint i;

	flags = g_ptr_array_new_with_free_func(g_free);
	pkgs = g_ptr_array_new();

	/*
	 * Bind the program's own symbols inside the module: a host that
	 * exports a symbol of the same name (tlw_user_main, when the host is
	 * itself a Tallow program) must not capture the program's calls.
	 */
	g_ptr_array_add(flags, g_strdup("-Wl,-Bsymbolic"));
	if (g_file_test(TLW_DEV_RT_DIR "/tallow-rt.h", G_FILE_TEST_EXISTS)
			&& g_file_test(TLW_DEV_OUT_DIR "/libtallow-rt-1.0.so", G_FILE_TEST_EXISTS)) {
		g_ptr_array_add(flags, g_strdup("-I" TLW_DEV_RT_DIR));
		g_ptr_array_add(flags, g_strdup("-L" TLW_DEV_OUT_DIR));
		g_ptr_array_add(flags, g_strdup("-Wl,-rpath," TLW_DEV_OUT_DIR));
		g_ptr_array_add(flags, g_strdup("-ltallow-rt-1.0"));
	} else {
		g_ptr_array_add(pkgs, (gpointer)"tallow-rt-1.0");
	}
	g_ptr_array_add(pkgs, (gpointer)"gio-2.0");
	for (i = 0; i < packages->len; i++)
		g_ptr_array_add(pkgs, g_ptr_array_index(packages, i));
	if (!add_pkg_flags(flags, pkgs, error))
		return NULL;
	g_ptr_array_add(flags, g_strdup("-lm"));
	return (GPtrArray *)g_steal_pointer(&flags);
}

static TallowBackend
effective_backend(
	TallowCompiler *self
){
	if (self->backend != TALLOW_BACKEND_AUTO)
		return self->backend;
	return tallow_compiler_have_gccjit() ? TALLOW_BACKEND_GCCJIT : TALLOW_BACKEND_GCC;
}

/* C file -> shared object with an in-process libgccjit driver */
static gboolean
compile_gccjit(
	const gchar    *c_file,
	const gchar    *so_file,
	GPtrArray      *flags,
	GError        **error
){
#ifdef TALLOW_HAVE_GCCJIT
	gcc_jit_context *ctx;
	const gchar *first;
	gboolean ok;
	guint i;

	/*
	 * The context builds no code of its own; the driver that links its
	 * (empty) output also compiles the rendered C file handed to it as a
	 * driver option, so the result is that C as a shared object.
	 */
	ctx = gcc_jit_context_acquire();
	gcc_jit_context_add_driver_option(ctx, c_file);
	gcc_jit_context_add_driver_option(ctx, "-std=gnu89");
	gcc_jit_context_add_driver_option(ctx, "-O2");
	gcc_jit_context_add_driver_option(ctx, "-fPIC");
	for (i = 0; i < flags->len; i++)
		gcc_jit_context_add_driver_option(ctx, (const gchar *)g_ptr_array_index(flags, i));
	gcc_jit_context_compile_to_file(ctx, GCC_JIT_OUTPUT_KIND_DYNAMIC_LIBRARY, so_file);
	first = gcc_jit_context_get_first_error(ctx);
	ok = first == NULL;
	if (!ok)
		g_set_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_TOOLCHAIN,
			"libgccjit could not compile %s: %s", c_file, first);
	gcc_jit_context_release(ctx);
	return ok && g_file_test(so_file, G_FILE_TEST_EXISTS);
#else
	(void)c_file;
	(void)so_file;
	(void)flags;
	g_set_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_TOOLCHAIN,
		"libtallow was built without libgccjit; use the gcc backend");
	return FALSE;
#endif
}

/* C file -> shared object with a gcc subprocess */
static gboolean
compile_gcc(
	const gchar    *c_file,
	const gchar    *so_file,
	GPtrArray      *flags,
	GError        **error
){
	g_autoptr(GPtrArray) argv = NULL;
	g_autofree gchar *err = NULL;
	gint status;
	guint i;

	argv = g_ptr_array_new();
	g_ptr_array_add(argv, (gpointer)"gcc");
	g_ptr_array_add(argv, (gpointer)"-std=gnu89");
	g_ptr_array_add(argv, (gpointer)"-O2");
	g_ptr_array_add(argv, (gpointer)"-fPIC");
	g_ptr_array_add(argv, (gpointer)"-shared");
	g_ptr_array_add(argv, (gpointer)"-o");
	g_ptr_array_add(argv, (gpointer)so_file);
	g_ptr_array_add(argv, (gpointer)c_file);
	for (i = 0; i < flags->len; i++)
		g_ptr_array_add(argv, g_ptr_array_index(flags, i));
	g_ptr_array_add(argv, NULL);
	if (!g_spawn_sync(NULL, (gchar **)argv->pdata, NULL,
			(GSpawnFlags)(G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL), NULL, NULL,
			NULL, &err, &status, error))
		return FALSE;
	if (!g_spawn_check_wait_status(status, NULL)) {
		g_set_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_TOOLCHAIN,
			"gcc could not compile %s:\n%s", c_file, err);
		return FALSE;
	}
	return TRUE;
}

/* the cache key: everything that decides the shared object's bytes */
static gchar *
cache_key(
	const gchar    *c_text,
	GPtrArray      *flags,
	TallowBackend   backend
){
	g_autoptr(GChecksum) sum = NULL;
	gchar *key;
	guint i;

	sum = g_checksum_new(G_CHECKSUM_SHA256);
	g_checksum_update(sum, (const guchar *)c_text, (gssize)strlen(c_text));
	for (i = 0; i < flags->len; i++) {
		g_checksum_update(sum, (const guchar *)"\n", 1);
		g_checksum_update(sum, (const guchar *)g_ptr_array_index(flags, i), -1);
	}
	g_checksum_update(sum, (const guchar *)(backend == TALLOW_BACKEND_GCCJIT ? "\ngccjit" : "\ngcc"), -1);
	key = g_strndup(g_checksum_get_string(sum), 32);
	return key;
}

/* the .tlw paths an outcome read, as a GPtrArray of strings */
static GPtrArray *
outcome_sources(
	TlwlibOutcome_ *outcome
){
	GPtrArray *out;
	guint i;

	out = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < outcome->sources->len; i++)
		g_ptr_array_add(out, g_strdup((const gchar *)g_ptr_array_index(outcome->sources, i)));
	return out;
}

gboolean
tallow_compiler_build(
	TallowCompiler *self,
	const gchar    *path,
	const gchar    *source,
	gboolean        reloadable,
	gchar         **out_so,
	gboolean       *out_from_cache,
	GPtrArray     **out_sources,
	GError        **error
){
	g_autoptr(TlwlibOutcome_) outcome = NULL;
	g_autoptr(GPtrArray) flags = NULL;
	g_autofree gchar *key = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *c_file = NULL;
	g_autofree gchar *so_file = NULL;
	g_autofree gchar *tmp_file = NULL;
	TallowBackend backend;
	gboolean ok;

	/* render, then work out how the C must be compiled */
	outcome = run_compile(self, path, source, TRUE, reloadable, error);
	if (outcome == NULL)
		return FALSE;
	flags = build_flags(outcome->packages, error);
	if (flags == NULL)
		return FALSE;
	backend = effective_backend(self);

	/* a cached shared object of the same C, flags and backend is reused */
	key = cache_key(outcome->c_text, flags, backend);
	dir = g_build_filename(self->cache_dir, key, NULL);
	so_file = g_build_filename(dir, "module.so", NULL);
	if (g_file_test(so_file, G_FILE_TEST_EXISTS)) {
		*out_from_cache = TRUE;
		*out_sources = outcome_sources(outcome);
		*out_so = (gchar *)g_steal_pointer(&so_file);
		return TRUE;
	}

	if (g_mkdir_with_parents(dir, 0755) != 0) {
		g_set_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_IO,
			"cannot create %s: %s", dir, g_strerror(errno));
		return FALSE;
	}
	c_file = g_build_filename(dir, "module.c", NULL);
	if (!g_file_set_contents(c_file, outcome->c_text, -1, error))
		return FALSE;

	/* compile beside the final name, then rename, so readers never see half a file */
	tmp_file = g_strdup_printf("%s.%d.tmp", so_file, (gint)getpid());
	if (backend == TALLOW_BACKEND_GCCJIT)
		ok = compile_gccjit(c_file, tmp_file, flags, error);
	else
		ok = compile_gcc(c_file, tmp_file, flags, error);
	if (!ok) {
		g_unlink(tmp_file);
		return FALSE;
	}
	if (g_rename(tmp_file, so_file) != 0) {
		g_set_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_IO,
			"cannot rename %s: %s", tmp_file, g_strerror(errno));
		g_unlink(tmp_file);
		return FALSE;
	}
	*out_from_cache = FALSE;
	*out_sources = outcome_sources(outcome);
	*out_so = (gchar *)g_steal_pointer(&so_file);
	return TRUE;
}

static TallowModule *
load(
	TallowCompiler *self,
	const gchar    *path,
	const gchar    *source,
	GError        **error
){
	g_autofree gchar *so_file = NULL;
	GPtrArray *sources;
	gboolean from_cache;

	sources = NULL;
	from_cache = FALSE;
	if (!tallow_compiler_build(self, path, source, self->reloadable, &so_file, &from_cache, &sources, error))
		return NULL;
	return tallow_module_open(self, path, source, so_file, from_cache, self->reloadable, sources, error);
}

TallowModule *
tallow_compiler_load_file(
	TallowCompiler *self,
	const gchar    *path,
	GError        **error
){
	g_return_val_if_fail(TALLOW_IS_COMPILER(self), NULL);
	g_return_val_if_fail(path != NULL, NULL);
	return load(self, path, NULL, error);
}

TallowModule *
tallow_compiler_load_source(
	TallowCompiler *self,
	const gchar    *path,
	const gchar    *source,
	GError        **error
){
	g_return_val_if_fail(TALLOW_IS_COMPILER(self), NULL);
	g_return_val_if_fail(path != NULL && source != NULL, NULL);
	return load(self, path, source, error);
}
