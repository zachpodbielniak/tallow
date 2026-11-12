/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-reload.h - what a program rendered with --reloadable tells its host.
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 *
 * A reloadable program calls its own functions through a table of function
 * pointers (one per program function) and exports tlw_reload_info(), which
 * lists every slot of that table with the implementation it was built
 * with, and the layout fingerprint of every GType it defines. A host
 * (libtallow's TallowModule) that loads a new build of the program repoints
 * the slots of every earlier build to the new implementations; GTypes an
 * earlier build registered are adopted by the new build when their layout
 * is unchanged (tlw_reload_adopt_type()).
 */

#if !defined(TALLOW_RT_INSIDE) && !defined(TALLOW_RT_COMPILATION)
#error "Only <tallow-rt.h> can be included directly."
#endif

#ifndef TLW_RELOAD_H
#define TLW_RELOAD_H

#include <glib.h>
#include <glib-object.h>

G_BEGIN_DECLS

/**
 * TLW_RELOAD_ABI:
 *
 * The version of #TlwReloadInfo a program was rendered against; a host
 * refuses a build with another one.
 */
#define TLW_RELOAD_ABI (1)

/**
 * TlwReloadFn: (skip)
 * @name: the function's C name
 * @signature: its C signature without names, e.g. `gint64(gint64,gint64)`
 * @slot: the table slot calls go through (a typed function pointer stored
 *   as a #GCallback)
 * @impl: the implementation this build carries
 *
 * One slot of a reloadable program's function table.
 */
typedef struct _TlwReloadFn TlwReloadFn;
struct _TlwReloadFn
{
	const gchar    *name;
	const gchar    *signature;
	GCallback      *slot;
	GCallback       impl;
};

/**
 * TlwReloadType: (skip)
 * @name: the registered GType name
 * @layout: the layout fingerprint: kind, parent, fields (name, C type,
 *   ownership, property) in order, signals and interfaces
 * @get_type: the build's get_type function; a host calls it before the
 *   swap for a type an earlier build registered, so the new build adopts
 *   it (fills its statics) before any of its code runs
 *
 * A GType a reloadable program defines.
 */
typedef struct _TlwReloadType TlwReloadType;
struct _TlwReloadType
{
	const gchar    *name;
	const gchar    *layout;
	GType         (*get_type)(void);
};

/**
 * TlwReloadInfo: (skip)
 * @abi: %TLW_RELOAD_ABI
 * @n_fns: the number of @fns
 * @fns: (array length=n_fns): the function table
 * @n_types: the number of @types
 * @types: (array length=n_types) (nullable): the GTypes
 *
 * What tlw_reload_info() of a reloadable program returns.
 */
typedef struct _TlwReloadInfo TlwReloadInfo;
struct _TlwReloadInfo
{
	guint                   abi;
	guint                   n_fns;
	const TlwReloadFn      *fns;
	guint                   n_types;
	const TlwReloadType    *types;
};

/**
 * TlwReloadInfoFunc: (skip)
 *
 * The type of a reloadable program's exported `tlw_reload_info`.
 *
 * Returns: (transfer none): the program's table and types
 */
typedef const TlwReloadInfo *(*TlwReloadInfoFunc)(void);

/**
 * tlw_reload_adopt_type:
 * @name: a GType name
 * @layout: the layout fingerprint the caller was built with
 *
 * Called by the get_type function of a reloadable program: an earlier
 * build of the program that registered @name with the same @layout hands
 * its type over, so instances made by the old code stay valid under the
 * new code.
 *
 * Returns: the registered type when its layout is @layout, else 0 (also
 *   when another layout is registered under @name; the caller's own
 *   registration then fails as it would without reloading)
 */
GType
tlw_reload_adopt_type(
	const gchar    *name,
	const gchar    *layout
);

/**
 * tlw_reload_mark_type:
 * @type: a type a reloadable program just registered
 * @layout: its layout fingerprint
 *
 * Records @layout on @type for tlw_reload_adopt_type() and
 * tlw_reload_type_compatible().
 */
void
tlw_reload_mark_type(
	GType           type,
	const gchar    *layout
);

/**
 * tlw_reload_type_compatible:
 * @name: a GType name
 * @layout: a layout fingerprint
 *
 * Whether a build defining @name with @layout can replace the running
 * code: true when no type of that name is registered, or when it was
 * registered by a reloadable program with the same layout.
 *
 * Returns: whether the layouts agree
 */
gboolean
tlw_reload_type_compatible(
	const gchar    *name,
	const gchar    *layout
);

/**
 * tlw_reload_type_layout:
 * @name: a GType name
 *
 * Returns: (nullable): the layout recorded for @name by
 *   tlw_reload_mark_type(), or %NULL
 */
const gchar *
tlw_reload_type_layout(
	const gchar    *name
);

G_END_DECLS

#endif /* TLW_RELOAD_H */
