/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tallow-compiler.h - the Tallow compiler as a GObject.
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 */

#if !defined(TALLOW_INSIDE) && !defined(TALLOW_COMPILATION)
#error "Only <tallow.h> can be included directly."
#endif

#ifndef TALLOW_COMPILER_H
#define TALLOW_COMPILER_H

#include <glib-object.h>
#include "tallow-module.h"

G_BEGIN_DECLS

/**
 * TALLOW_COMPILER_ERROR:
 *
 * Error domain of #TallowCompiler; codes are #TallowCompilerError.
 */
#define TALLOW_COMPILER_ERROR (tallow_compiler_error_quark())

/**
 * TallowCompilerError:
 * @TALLOW_COMPILER_ERROR_FAILED: the program has errors; the message is the
 *   diagnostic report and tallow_compiler_get_diagnostics() lists them
 * @TALLOW_COMPILER_ERROR_TOOLCHAIN: the C compiler (libgccjit or gcc)
 *   rejected the rendered C or could not run
 * @TALLOW_COMPILER_ERROR_LOAD: the shared object could not be loaded
 * @TALLOW_COMPILER_ERROR_IO: a cache file could not be written
 * @TALLOW_COMPILER_ERROR_RELOAD: a hot reload was refused: the module was
 *   not built reloadable, or a GType's layout changed (the running code is
 *   kept; since 0.21)
 *
 * Errors of #TallowCompiler.
 */
typedef enum
{
	TALLOW_COMPILER_ERROR_FAILED,
	TALLOW_COMPILER_ERROR_TOOLCHAIN,
	TALLOW_COMPILER_ERROR_LOAD,
	TALLOW_COMPILER_ERROR_IO,
	TALLOW_COMPILER_ERROR_RELOAD
} TallowCompilerError;

/**
 * TallowBackend:
 * @TALLOW_BACKEND_AUTO: libgccjit when libtallow was built with it, else gcc
 * @TALLOW_BACKEND_GCCJIT: in-process libgccjit
 * @TALLOW_BACKEND_GCC: a `gcc` subprocess
 *
 * How tallow_compiler_load_file() turns rendered C into a shared object.
 */
typedef enum
{
	TALLOW_BACKEND_AUTO,
	TALLOW_BACKEND_GCCJIT,
	TALLOW_BACKEND_GCC
} TallowBackend;

#define TALLOW_TYPE_BACKEND (tallow_backend_get_type())
#define TALLOW_TYPE_DIAGNOSTIC (tallow_diagnostic_get_type())

/**
 * TallowDiagnostic:
 * @file: source path
 * @line: 1-based line
 * @col: 1-based column
 * @code: stable code, e.g. "E0301"
 * @message: the message
 *
 * One diagnostic of a compile.
 */
typedef struct
{
	gchar  *file;
	gint    line;
	gint    col;
	gchar  *code;
	gchar  *message;
} TallowDiagnostic;

#define TALLOW_TYPE_COMPILER (tallow_compiler_get_type())
G_DECLARE_FINAL_TYPE(TallowCompiler, tallow_compiler, TALLOW, COMPILER, GObject)

GQuark
tallow_compiler_error_quark(
	void
);

GType
tallow_backend_get_type(
	void
);

GType
tallow_diagnostic_get_type(
	void
);

/**
 * tallow_diagnostic_copy:
 * @self: a diagnostic
 *
 * Returns: (transfer full): a copy
 */
TallowDiagnostic *
tallow_diagnostic_copy(
	const TallowDiagnostic *self
);

/**
 * tallow_diagnostic_free:
 * @self: (transfer full) (nullable): a diagnostic
 */
void
tallow_diagnostic_free(
	TallowDiagnostic   *self
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(TallowDiagnostic, tallow_diagnostic_free)

/**
 * tallow_compiler_new:
 *
 * A compiler with the default standard library (the source tree's when
 * libtallow runs from it, else the installed one).
 *
 * Returns: (transfer full): a new compiler
 */
TallowCompiler *
tallow_compiler_new(
	void
);

/**
 * tallow_compiler_get_std_dir:
 * @self: a compiler
 *
 * Returns: (transfer none): the standard library directory
 */
const gchar *
tallow_compiler_get_std_dir(
	TallowCompiler *self
);

/**
 * tallow_compiler_set_std_dir:
 * @self: a compiler
 * @dir: (nullable): the standard library directory, or %NULL for the default
 */
void
tallow_compiler_set_std_dir(
	TallowCompiler *self,
	const gchar    *dir
);

/**
 * tallow_compiler_add_include_dir:
 * @self: a compiler
 * @dir: a directory searched for imported modules
 */
void
tallow_compiler_add_include_dir(
	TallowCompiler *self,
	const gchar    *dir
);

/**
 * tallow_compiler_get_line_directives:
 * @self: a compiler
 *
 * Returns: whether rendered C carries `#line` directives
 */
gboolean
tallow_compiler_get_line_directives(
	TallowCompiler *self
);

/**
 * tallow_compiler_set_line_directives:
 * @self: a compiler
 * @line_directives: whether rendered C carries `#line` directives
 */
void
tallow_compiler_set_line_directives(
	TallowCompiler *self,
	gboolean        line_directives
);

/**
 * tallow_compiler_get_reloadable:
 * @self: a compiler
 *
 * Returns: whether renders and loads use the reloadable form (calls
 *   through a function table, see tallow_module_reload())
 */
gboolean
tallow_compiler_get_reloadable(
	TallowCompiler *self
);

/**
 * tallow_compiler_set_reloadable:
 * @self: a compiler
 * @reloadable: whether renders and loads use the reloadable form
 *
 * The reloadable form is what `tallow render --reloadable` writes: every
 * program function is called through a table a later build can repoint,
 * and the program's GTypes are adopted by a later build whose layout is
 * unchanged. Modules loaded while this is set can be hot-reloaded with
 * tallow_module_reload(). Off by default; the plain form is unchanged.
 */
void
tallow_compiler_set_reloadable(
	TallowCompiler *self,
	gboolean        reloadable
);

/**
 * tallow_compiler_get_backend:
 * @self: a compiler
 *
 * Returns: the backend tallow_compiler_load_file() uses
 */
TallowBackend
tallow_compiler_get_backend(
	TallowCompiler *self
);

/**
 * tallow_compiler_set_backend:
 * @self: a compiler
 * @backend: the backend
 */
void
tallow_compiler_set_backend(
	TallowCompiler *self,
	TallowBackend   backend
);

/**
 * tallow_compiler_get_cache_dir:
 * @self: a compiler
 *
 * Returns: (transfer none): where loaded modules are cached
 */
const gchar *
tallow_compiler_get_cache_dir(
	TallowCompiler *self
);

/**
 * tallow_compiler_set_cache_dir:
 * @self: a compiler
 * @dir: (nullable): the cache directory, or %NULL for
 *   `$XDG_CACHE_HOME/tallow/jit`
 */
void
tallow_compiler_set_cache_dir(
	TallowCompiler *self,
	const gchar    *dir
);

/**
 * tallow_compiler_have_gccjit:
 *
 * Returns: whether libtallow was built with libgccjit
 */
gboolean
tallow_compiler_have_gccjit(
	void
);

/**
 * tallow_compiler_check_file:
 * @self: a compiler
 * @path: a `.tlw` file
 * @error: return location for a #TALLOW_COMPILER_ERROR
 *
 * Loads and type-checks @path and its imports.
 *
 * Returns: %TRUE when the program has no errors
 */
gboolean
tallow_compiler_check_file(
	TallowCompiler *self,
	const gchar    *path,
	GError        **error
);

/**
 * tallow_compiler_check_source:
 * @self: a compiler
 * @path: the name the source is known by (diagnostics, relative imports)
 * @source: the program text, standing in for the file at @path
 * @error: return location for a #TALLOW_COMPILER_ERROR
 *
 * Returns: %TRUE when the program has no errors
 */
gboolean
tallow_compiler_check_source(
	TallowCompiler *self,
	const gchar    *path,
	const gchar    *source,
	GError        **error
);

/**
 * tallow_compiler_render_file:
 * @self: a compiler
 * @path: a `.tlw` file
 * @error: return location for a #TALLOW_COMPILER_ERROR
 *
 * Renders @path to C; the header is then available from
 * tallow_compiler_get_header().
 *
 * Returns: (transfer full): the C, or %NULL with @error set
 */
gchar *
tallow_compiler_render_file(
	TallowCompiler *self,
	const gchar    *path,
	GError        **error
);

/**
 * tallow_compiler_render_source:
 * @self: a compiler
 * @path: the name the source is known by
 * @source: the program text
 * @error: return location for a #TALLOW_COMPILER_ERROR
 *
 * Returns: (transfer full): the C, or %NULL with @error set
 */
gchar *
tallow_compiler_render_source(
	TallowCompiler *self,
	const gchar    *path,
	const gchar    *source,
	GError        **error
);

/**
 * tallow_compiler_get_header:
 * @self: a compiler
 *
 * Returns: (transfer none): the header of the last successful render
 *   (empty before one)
 */
const gchar *
tallow_compiler_get_header(
	TallowCompiler *self
);

/**
 * tallow_compiler_get_report:
 * @self: a compiler
 *
 * Returns: (transfer none): the last compile's diagnostics formatted as
 *   the command line prints them (empty when there were none)
 */
const gchar *
tallow_compiler_get_report(
	TallowCompiler *self
);

/**
 * tallow_compiler_get_diagnostics:
 * @self: a compiler
 *
 * Returns: (transfer none) (element-type TallowDiagnostic): the last
 *   compile's diagnostics
 */
GPtrArray *
tallow_compiler_get_diagnostics(
	TallowCompiler *self
);

/**
 * tallow_compiler_load_file:
 * @self: a compiler
 * @path: a `.tlw` file
 * @error: return location for a #TALLOW_COMPILER_ERROR
 *
 * Renders @path, compiles the C to a shared object with the backend
 * (cached by content under the cache directory) and loads it.
 *
 * Returns: (transfer full): the loaded module, or %NULL with @error set
 */
TallowModule *
tallow_compiler_load_file(
	TallowCompiler *self,
	const gchar    *path,
	GError        **error
);

/**
 * tallow_compiler_load_source:
 * @self: a compiler
 * @path: the name the source is known by
 * @source: the program text
 * @error: return location for a #TALLOW_COMPILER_ERROR
 *
 * Returns: (transfer full): the loaded module, or %NULL with @error set
 */
TallowModule *
tallow_compiler_load_source(
	TallowCompiler *self,
	const gchar    *path,
	const gchar    *source,
	GError        **error
);

G_END_DECLS

#endif /* TALLOW_COMPILER_H */
