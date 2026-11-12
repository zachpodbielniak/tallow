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

G_END_DECLS

#endif /* TALLOW_MODULE_H */
