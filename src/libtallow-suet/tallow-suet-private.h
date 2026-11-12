/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tallow-suet-private.h - libtallow-suet's internals the tests reach
 * (not exported: the version script keeps only tallow_suet_*).
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 */

#ifndef TALLOW_SUET_PRIVATE_H
#define TALLOW_SUET_PRIVATE_H

#include "tallow-suet.h"

G_BEGIN_DECLS

/* the live heap objects of the loaded program's machine, after a
 * collection with `collect` (-1 when none is loaded) */
gint64 _tallow_suet_heap_live(TallowSuet *self, gboolean collect);

G_END_DECLS

#endif /* TALLOW_SUET_PRIVATE_H */
