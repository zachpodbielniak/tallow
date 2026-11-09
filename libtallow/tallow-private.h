/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tallow-private.h - libtallow internals shared between its sources.
 */

#ifndef TALLOW_PRIVATE_H
#define TALLOW_PRIVATE_H

#include "tallow-module.h"

G_BEGIN_DECLS

/*
 * Opens the shared object at @path (G_MODULE_BIND_LOCAL, so two programs'
 * symbols never collide). Errors are TALLOW_COMPILER_ERROR_LOAD.
 */
TallowModule *
tallow_module_open(
	const gchar    *path,
	gboolean        from_cache,
	GError        **error
);

G_END_DECLS

#endif /* TALLOW_PRIVATE_H */
