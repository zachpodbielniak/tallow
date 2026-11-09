/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* A hand-written C consumer of the header tallow generated for lib_shapes.tlw. */
#include "lib_shapes.h"
#include <stdio.h>

int
main(
	void
){
	g_autoptr(ShapesShape) sq = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GError) error = NULL;
	gint64 out;

	sq = shapes_make(SHAPES_KIND_SQUARE, 3.0);
	text = shapes_describe(sq);
	printf("%s: %g\n", text, shapes_area(sq));
	if (shapes_checked_size(4, &out, &error))
		printf("checked %" G_GINT64_FORMAT "\n", out);
	if (!shapes_checked_size(-1, &out, &error))
		printf("error: %s\n", error->message);
	return 0;
}
