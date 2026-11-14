/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-reload.c - GType layout fingerprints for reloadable programs.
 *
 * A reloadable program's get_type marks the types it registers with their
 * layout (interned, so the string outlives the shared object that
 * registered it) and asks before registering whether an earlier build left
 * a type of the same name and layout to adopt.
 */

#ifndef TALLOW_RT_COMPILATION
#define TALLOW_RT_COMPILATION
#endif
#include "tallow-rt.h"

#include <string.h>

/* the quark the layout is stored under on a type */
static GQuark
layout_quark(
	void
){
	return g_quark_from_static_string("tallow-reload-layout");
}

const gchar *
tlw_reload_type_layout(
	const gchar    *name
){
	GType type;

	g_return_val_if_fail(name != NULL, NULL);
	type = g_type_from_name(name);
	if (type == 0)
		return NULL;
	return (const gchar *)g_type_get_qdata(type, layout_quark());
}

GType
tlw_reload_adopt_type(
	const gchar    *name,
	const gchar    *layout
){
	GType type;
	const gchar *have;

	g_return_val_if_fail(name != NULL && layout != NULL, 0);
	type = g_type_from_name(name);
	if (type == 0)
		return 0;
	have = (const gchar *)g_type_get_qdata(type, layout_quark());
	if (have == NULL || strcmp(have, layout) != 0)
		return 0;
	return type;
}

void
tlw_reload_mark_type(
	GType           type,
	const gchar    *layout
){
	g_return_if_fail(type != 0 && layout != NULL);
	g_type_set_qdata(type, layout_quark(), (gpointer)g_intern_string(layout));
}

gboolean
tlw_reload_type_compatible(
	const gchar    *name,
	const gchar    *layout
){
	g_return_val_if_fail(name != NULL && layout != NULL, FALSE);
	if (g_type_from_name(name) == 0)
		return TRUE;
	return tlw_reload_adopt_type(name, layout) != 0;
}

/* ---- the reload state (@state, 0.29) ---- */

TlwStateCell *
tlw_state_cell_new(
	void
){
	return g_new0(TlwStateCell, 1);
}

void
tlw_state_cell_clear(
	TlwStateCell   *cell
){
	gpointer value;
	GDestroyNotify free_fn;

	g_return_if_fail(cell != NULL);
	/* empty the cell first: freeing may run code that looks at it */
	value = cell->value;
	free_fn = cell->free;
	cell->value = NULL;
	cell->layout = NULL;
	cell->free = NULL;
	if (value != NULL && free_fn != NULL)
		free_fn(value);
}

void
tlw_state_cell_free(
	TlwStateCell   *cell
){
	if (cell == NULL)
		return;
	tlw_state_cell_clear(cell);
	g_free(cell);
}

gpointer
tlw_state_cell_get(
	TlwStateCell   *cell,
	const gchar    *layout,
	gpointer      (*init)(void),
	GDestroyNotify  free
){
	gpointer value;

	g_return_val_if_fail(cell != NULL && layout != NULL && init != NULL, NULL);
	if (cell->value != NULL) {
		/* interned: a layout from any build compares by pointer */
		if (cell->layout != g_intern_string(layout))
			tlw_panic("the reload state was migrated to another layout; this code was built for the earlier one "
				"(a closure an older build made? read the state in a named function)");
		return cell->value;
	}
	if (cell->busy)
		tlw_panic("the reload state's init function reads the state it is making");
	/* the first use: make it */
	cell->busy = TRUE;
	value = init();
	cell->busy = FALSE;
	if (cell->value != NULL) {
		/* init set the state itself: keep the one it set */
		if (value != NULL && value != cell->value)
			free(value);
		return cell->value;
	}
	cell->value = value;
	cell->layout = g_intern_string(layout);
	cell->free = free;
	return value;
}

void
tlw_state_cell_set(
	TlwStateCell   *cell,
	const gchar    *layout,
	gpointer        value,
	gsize           size,
	GDestroyNotify  free
){
	gpointer old;
	GDestroyNotify old_free;
	gpointer tmp;

	g_return_if_fail(cell != NULL && layout != NULL);
	if (cell->value != NULL && value != NULL && value != cell->value && size > 0 &&
		cell->layout == g_intern_string(layout)) {
		/* the same layout: the state keeps its address (what an earlier
		 * get() returned stays the state); @value's contents move in and
		 * the earlier contents are freed in @value's shell */
		tmp = g_malloc(size);
		memcpy(tmp, cell->value, size);
		memcpy(cell->value, value, size);
		memcpy(value, tmp, size);
		g_free(tmp);
		free(value);
		return;
	}
	old = cell->value;
	old_free = cell->free;
	cell->value = value;
	cell->layout = value != NULL ? g_intern_string(layout) : NULL;
	cell->free = value != NULL ? free : NULL;
	if (old != NULL && old != value && old_free != NULL)
		old_free(old);
}
