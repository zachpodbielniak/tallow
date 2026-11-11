/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * A C consumer of lib_zoo.tlw: the classes through plain GObject API
 * (g_object_new / g_object_set / g_signal_connect), and the typelib
 * compiled from the emitted GIR, read back with g-ir-generate.
 */
#include "lib_zoo.h"
#include <stdio.h>
#include <string.h>

static void
on_fed(
	ZooAnimal      *a,
	const gchar    *food,
	gint64          grams,
	gpointer        data
){
	(void)data;
	printf("%s ate %" G_GINT64_FORMAT " g of %s\n", zoo_animal_get_name(a), grams, food);
}

/* the typelib names what the GIR described */
static void
check_typelib(
	const gchar    *dir
){
	g_autofree gchar *out = NULL;
	g_autofree gchar *cmd = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *wanted[] = {
		"<class name=\"Animal\"", "<class name=\"Dog\" parent=\"Animal\"", "<implements name=\"Speaker\"/>",
		"<interface name=\"Speaker\"", "<property name=\"good\"", "<glib:signal name=\"fed\"",
		"<method name=\"feed\"", "<record name=\"Point\"", "glib:get-type=\"zoo_point_get_type\"",
		"<function name=\"make_dog\"", NULL
	};
	guint i;

	/* the typelib sits next to this program (the test's scratch directory) */
	cmd = g_strdup_printf("g-ir-generate '%s/Lib-1.0.typelib'", dir);
	if (!g_spawn_command_line_sync(cmd, &out, NULL, NULL, &error)) {
		printf("g-ir-generate: %s\n", error->message);
		return;
	}
	for (i = 0; wanted[i] != NULL; i++)
		printf("typelib %s: %s\n", wanted[i], strstr(out, wanted[i]) != NULL ? "yes" : "no");
}

int
main(
	int             argc,
	char          **argv
){
	g_autofree gchar *dir = g_path_get_dirname(argv[0]);
	g_autoptr(ZooDog) d = NULL;
	g_autofree gchar *said = NULL;
	g_autofree gchar *name = NULL;
	gboolean good = FALSE;

	d = (ZooDog *)g_object_new(zoo_dog_get_type(), NULL);
	g_object_set(d, "name", "Rex", "legs", (gint64)4, "good", TRUE, NULL);
	g_object_get(d, "name", &name, "good", &good, NULL);
	printf("%s good=%d speaker=%d\n", name, good, g_type_is_a(G_OBJECT_TYPE(d), zoo_speaker_get_type()));
	g_signal_connect(d, "fed", G_CALLBACK(on_fed), NULL);
	zoo_feed((ZooAnimal *)d, 300);
	said = zoo_speaker_speak((ZooSpeaker *)d);
	printf("%s\n", said);
	(void)argc;
	check_typelib(dir);
	return 0;
}
