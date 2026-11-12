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
