/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tallow-private.h - libtallow internals shared between its sources.
 */

#ifndef TALLOW_PRIVATE_H
#define TALLOW_PRIVATE_H

#include "tallow-compiler.h"
#include "tallow-module.h"

G_BEGIN_DECLS

/*
 * One build of a program to a shared object: render (the reloadable form
 * when @reloadable), compile or reuse the cache. Sets @out_so (the .so
 * path), @out_from_cache and @out_sources (every .tlw the compile read).
 * @source may be NULL (read @path).
 */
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
);

/*
 * Opens the shared object at @so_path (G_MODULE_BIND_LOCAL, so two
 * programs' symbols never collide) as the first generation of a module.
 * @compiler, @path and @source (nullable) are what a reload rebuilds;
 * @sources (taken) the .tlw files a watch monitors. Errors are
 * TALLOW_COMPILER_ERROR_LOAD.
 */
TallowModule *
tallow_module_open(
	TallowCompiler *compiler,
	const gchar    *path,
	const gchar    *source,
	const gchar    *so_path,
	gboolean        from_cache,
	gboolean        reloadable,
	GPtrArray      *sources,
	GError        **error
);

G_END_DECLS

#endif /* TALLOW_PRIVATE_H */
