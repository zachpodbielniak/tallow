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
#define TLW_RELOAD_ABI (2)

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
 * TlwReloadMigration: (skip)
 * @name: the `@migrate` function's Tallow name
 * @from: the layout fingerprint of the state it takes
 * @run: calls it: takes @old (transfer full; consumed even when it fails)
 *   and returns the new state, or %NULL with @error set
 *
 * One `@migrate` function of a reloadable program (since 0.29).
 */
typedef struct _TlwReloadMigration TlwReloadMigration;
struct _TlwReloadMigration
{
	const gchar    *name;
	const gchar    *from;
	gpointer      (*run)(gpointer old, GError **error);
};

/**
 * TlwReloadState: (skip)
 * @name: the `@state` struct's Tallow name
 * @layout: its layout fingerprint (field names, types and ownership; the
 *   names of the program's own structs and sums left out)
 * @decl: its Tallow declaration, with the structs and sums it holds
 * @free: frees a value of it
 * @n_migrations: the number of @migrations
 * @migrations: (array length=n_migrations) (nullable): its `@migrate`
 *   functions
 *
 * The reload state of a reloadable program (since 0.29).
 */
typedef struct _TlwReloadState TlwReloadState;
struct _TlwReloadState
{
	const gchar                *name;
	const gchar                *layout;
	const gchar                *decl;
	GDestroyNotify              free;
	guint                       n_migrations;
	const TlwReloadMigration   *migrations;
};

/**
 * TlwReloadInfo: (skip)
 * @abi: %TLW_RELOAD_ABI
 * @n_fns: the number of @fns
 * @fns: (array length=n_fns): the function table
 * @n_types: the number of @types
 * @types: (array length=n_types) (nullable): the GTypes
 * @state: (nullable): the reload state, %NULL without a `@state` struct
 *   (ABI 2, since 0.29)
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
	const TlwReloadState   *state;
};

/**
 * TlwStateCell: (skip)
 * @value: the state, or %NULL before its first use
 * @layout: (nullable): the layout fingerprint of @value (interned)
 * @free: (nullable): frees @value
 * @busy: the state's init function is running
 *
 * Where a program's `@state` value lives (since 0.29). Each build has
 * its own, exported as `TlwStateCell *tlw_state_cell`; a host that loads
 * several builds of one program points them all at one cell it owns
 * (tlw_state_cell_new()), so the state outlives the builds and a reload
 * moves or migrates it in place.
 */
typedef struct _TlwStateCell TlwStateCell;
struct _TlwStateCell
{
	gpointer        value;
	const gchar    *layout;
	GDestroyNotify  free;
	gboolean        busy;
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

/**
 * tlw_state_cell_new: (skip)
 *
 * An empty state cell, for a host (since 0.29).
 *
 * Returns: (transfer full): a new cell; free it with tlw_state_cell_free()
 */
TlwStateCell *
tlw_state_cell_new(
	void
);

/**
 * tlw_state_cell_free: (skip)
 * @cell: (nullable) (transfer full): a cell from tlw_state_cell_new()
 *
 * Frees the state @cell holds, then @cell.
 */
void
tlw_state_cell_free(
	TlwStateCell   *cell
);

/**
 * tlw_state_cell_clear: (skip)
 * @cell: a cell
 *
 * Frees the state @cell holds; the cell is empty afterwards.
 */
void
tlw_state_cell_clear(
	TlwStateCell   *cell
);

/**
 * tlw_state_cell_get: (skip)
 * @cell: the cell
 * @layout: the layout fingerprint the caller was built with
 * @init: makes the state when the cell is empty
 * @free: frees a state the caller made
 *
 * The `<state>_get()` of a program with a `@state` struct. Panics when the
 * cell holds a state of another layout (code of an older build, such as a
 * closure it made, reading a state a reload migrated), or when @init reads
 * the state it is making.
 *
 * Returns: (transfer none): the state
 */
gpointer
tlw_state_cell_get(
	TlwStateCell   *cell,
	const gchar    *layout,
	gpointer      (*init)(void),
	GDestroyNotify  free
);

/**
 * tlw_state_cell_set: (skip)
 * @cell: the cell
 * @layout: the layout fingerprint of @value
 * @value: (transfer full): the new state
 * @size: the size of the state's C struct
 * @free: frees @value
 *
 * The `<state>_set()` of a program with a `@state` struct. When the cell
 * holds a state of the same layout, the state keeps its address: the
 * contents of @value move into it and its earlier contents are freed (so
 * a pointer an earlier tlw_state_cell_get() returned reads the new state).
 * Otherwise the earlier state is freed and @value stored.
 */
void
tlw_state_cell_set(
	TlwStateCell   *cell,
	const gchar    *layout,
	gpointer        value,
	gsize           size,
	GDestroyNotify  free
);

G_END_DECLS

#endif /* TLW_RELOAD_H */
