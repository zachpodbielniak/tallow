/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * suet-dispatch.h - the table of runtime functions suet calls by name.
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 *
 * The table itself (suet-dispatch.c) is generated at build time by
 * src/suet/gen-dispatch.sh from the `extern fn` declarations of the
 * standard library, so every prelude and tallow.math function and the
 * runtime functions the lowering uses resolve without dlsym.
 */

#ifndef SUET_DISPATCH_H
#define SUET_DISPATCH_H

#include <glib.h>

G_BEGIN_DECLS

/* one entry: a C symbol and its address; the table ends with { NULL, NULL } */
typedef struct {
	const gchar *name;
	gpointer     fn;
} SuetSym;

extern const SuetSym suet_dispatch[];

G_END_DECLS

#endif /* SUET_DISPATCH_H */
