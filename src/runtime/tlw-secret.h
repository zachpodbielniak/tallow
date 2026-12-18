/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-secret.h - owned memory that is wiped before it is freed.
 *
 * A Tallow `@secret newtype` (docs/language/newtypes.org#secret) over `str`
 * or `[u8]` is released with these instead of g_free / g_array_unref. The
 * wipe is explicit_bzero(), which the compiler may not drop as a dead store.
 */

#if !defined(TALLOW_RT_INSIDE) && !defined(TALLOW_RT_COMPILATION)
#error "Only <tallow-rt.h> can be included directly."
#endif

#ifndef TLW_SECRET_H
#define TLW_SECRET_H

#include <glib.h>

G_BEGIN_DECLS

/**
 * tlw_secret_wipe:
 * @s: (nullable): a string, overwritten in place
 *
 * Overwrites every byte of @s up to its NUL with zeros.
 */
void
tlw_secret_wipe(
	gchar          *s
);

/**
 * tlw_secret_free:
 * @s: (transfer full) (nullable): a string
 *
 * Wipes @s, then frees it.
 */
void
tlw_secret_free(
	gchar          *s
);

/**
 * tlw_secret_cleanup: (skip)
 * @s: the address of a local that owns a string
 *
 * The cleanup handler of a local holding a secret string.
 */
void
tlw_secret_cleanup(
	gchar         **s
);

/**
 * tlw_secret_bytes_wipe:
 * @a: (nullable) (element-type guint8): an array, overwritten in place
 *
 * Overwrites every element of @a with zeros; its length stays.
 */
void
tlw_secret_bytes_wipe(
	GArray         *a
);

/**
 * tlw_secret_bytes_free:
 * @a: (transfer full) (nullable) (element-type guint8): an array
 *
 * Wipes @a, then drops the reference to it.
 */
void
tlw_secret_bytes_free(
	GArray         *a
);

/**
 * tlw_secret_bytes_cleanup: (skip)
 * @a: the address of a local that owns an array
 *
 * The cleanup handler of a local holding secret bytes.
 */
void
tlw_secret_bytes_cleanup(
	GArray        **a
);

G_END_DECLS

#endif /* TLW_SECRET_H */
