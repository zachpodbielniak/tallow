/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tallow-module.h - a Tallow program compiled to a shared object and
 * loaded into the calling process.
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 */

#if !defined(TALLOW_INSIDE) && !defined(TALLOW_COMPILATION)
#error "Only <tallow.h> can be included directly."
#endif

#ifndef TALLOW_MODULE_H
#define TALLOW_MODULE_H

#include <glib-object.h>

G_BEGIN_DECLS

#define TALLOW_TYPE_MODULE (tallow_module_get_type())
G_DECLARE_FINAL_TYPE(TallowModule, tallow_module, TALLOW, MODULE, GObject)

/**
 * tallow_module_get_path:
 * @self: a module
 *
 * Returns: (transfer none): the shared object's path
 */
const gchar *
tallow_module_get_path(
	TallowModule   *self
);

/**
 * tallow_module_get_from_cache:
 * @self: a module
 *
 * Returns: whether the shared object came from the cache instead of being
 *   compiled for this load
 */
gboolean
tallow_module_get_from_cache(
	TallowModule   *self
);

/**
 * tallow_module_lookup: (skip)
 * @self: a module
 * @symbol: a C symbol, e.g. a function the program defines
 *
 * Returns: (nullable): the symbol's address, or %NULL
 */
gpointer
tallow_module_lookup(
	TallowModule   *self,
	const gchar    *symbol
);

/**
 * tallow_module_has_main:
 * @self: a module
 *
 * Returns: whether the program defines `main`
 */
gboolean
tallow_module_has_main(
	TallowModule   *self
);

/**
 * tallow_module_run_main:
 * @self: a module
 * @args: (element-type utf8) (nullable): the program's arguments (without
 *   the program name)
 * @error: return location for a #TALLOW_COMPILER_ERROR
 *
 * Calls the program's `main` in this process and thread. A program that
 * calls `exit` (or panics) ends the host process too. A program that
 * declares capabilities (`uses ...`, tallow 0.18) is not sandboxed here:
 * the sandbox could never be lifted from the host, so run_main calls
 * tlw_caps_inhibit() first; run the program as its own process (`tallow
 * build`) to have `main` apply it.
 *
 * Returns: the program's exit status, or -1 with @error set when it has
 *   no `main`
 */
gint
tallow_module_run_main(
	TallowModule   *self,
	GPtrArray      *args,
	GError        **error
);

/**
 * tallow_module_get_reloadable:
 * @self: a module
 *
 * Returns: whether the module was built reloadable (see
 *   tallow_compiler_set_reloadable()) and so can be hot-reloaded
 */
gboolean
tallow_module_get_reloadable(
	TallowModule   *self
);

/**
 * tallow_module_get_generation:
 * @self: a module
 *
 * Returns: how many reloads have been applied (0 for the first build)
 */
guint
tallow_module_get_generation(
	TallowModule   *self
);

/**
 * tallow_module_get_sources:
 * @self: a module
 *
 * Returns: (transfer none) (element-type utf8): the Tallow source files the
 *   current build read: the root and every import, standard library
 *   included
 */
GPtrArray *
tallow_module_get_sources(
	TallowModule   *self
);

/**
 * tallow_module_reload:
 * @self: a reloadable module
 * @source: (nullable): new source text for the root file, or %NULL to read
 *   it (and its imports) from disk again
 * @error: return location for a #TALLOW_COMPILER_ERROR
 *
 * Rebuilds the program with the compiler that loaded it and, when the
 * build is acceptable, swaps it in at a safe point: an idle callback on the
 * main context that was the thread default when the module was loaded, so
 * the swap never happens while a callback of the program runs. The swap
 * repoints every function slot of every earlier build whose name and C
 * signature the new build still has, so stored callbacks, signal handlers
 * and class methods reach the new code; frames already running finish in
 * the old code. Instances of `@gtype` classes keep their state when the
 * class's layout is unchanged. #TallowModule::reloaded is emitted after
 * the swap.
 *
 * Nothing is swapped, #TallowModule::reload-failed is emitted and %FALSE
 * returned when the module is not reloadable, the program has errors (the
 * compiler's report and diagnostics describe them), the toolchain fails,
 * or a registered GType's layout (fields, their types and order, parent,
 * properties, signals, interfaces) changed: the old code keeps running.
 * Earlier builds stay loaded until the module is finalized.
 *
 * Returns: %TRUE when the new build was accepted and its swap queued
 */
gboolean
tallow_module_reload(
	TallowModule   *self,
	const gchar    *source,
	GError        **error
);

/**
 * tallow_module_watch:
 * @self: a reloadable module loaded from a file
 * @error: return location for a #TALLOW_COMPILER_ERROR
 *
 * Monitors the module's sources (tallow_module_get_sources()) with
 * #GFileMonitor and calls tallow_module_reload() shortly after one of them
 * changes; the outcome arrives as #TallowModule::reloaded or
 * #TallowModule::reload-failed. The monitors follow the import set of each
 * accepted build. The main context of the load must be iterated.
 *
 * Returns: %TRUE when watching
 */
gboolean
tallow_module_watch(
	TallowModule   *self,
	GError        **error
);

/**
 * tallow_module_unwatch:
 * @self: a module
 *
 * Stops what tallow_module_watch() started.
 */
void
tallow_module_unwatch(
	TallowModule   *self
);

G_END_DECLS

#endif /* TALLOW_MODULE_H */
