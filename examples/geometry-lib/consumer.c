/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * consumer.c - plain C using the geometry library written in Tallow.
 *
 * Nothing here knows the library is Tallow: it includes the generated
 * header, calls geo_* functions, frees what the annotations say it owns,
 * and handles a GError the usual GLib way.
 */

#include <glib.h>
#include "geometry.h"

int
main(
	void
){
	g_autoptr(GeoShape) circle = NULL;
	g_autoptr(GeoShape) square = NULL;
	g_autoptr(GeoShape) bigger = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *text2 = NULL;

	circle = geo_make(GEO_KIND_CIRCLE, 1.5, "wheel");
	square = geo_make(GEO_KIND_SQUARE, 2.0, "tile");

	text = geo_describe(circle);
	g_print("%s\n", text);
	g_print("total area %.2f\n", geo_area(circle) + geo_area(square));

	/* a fallible call: NULL and a GError on failure */
	bigger = geo_scaled(square, 3.0, &error);
	text2 = geo_describe(bigger);
	g_print("%s\n", text2);
	if (geo_scaled(square, -1.0, &error) == NULL)
		g_print("error: %s\n", error->message);
	return 0;
}
