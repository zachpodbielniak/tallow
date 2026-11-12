/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tallow-watch - run a Tallow program and hot-reload it as its sources
 * change (what `tallow run --watch` hands over to).
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 *
 * Loads FILE through libtallow with TallowCompiler:reloadable set, watches
 * FILE and every module it imports (tallow_module_watch()) and calls the
 * program's main in this process. A program that runs a GLib main loop on
 * the default context is reloaded in place: each accepted rebuild is
 * swapped in at a safe point of its loop. Diagnostics of a rejected rebuild
 * (errors, a changed GType layout) are printed and the old code keeps
 * running. When main returns, tallow-watch waits for the next accepted
 * rebuild and runs main again. A first build that fails is retried when
 * FILE changes. Interrupt (Ctrl-C) to stop.
 */

#include "tallow.h"

#include <gio/gio.h>
#include <glib-unix.h>
#include <stdio.h>
#include <stdlib.h>

static gchar **opt_includes = NULL;
static gchar *opt_std = NULL;
static gboolean opt_verbose = FALSE;
static gboolean opt_license = FALSE;
static gchar **opt_rest = NULL;

static const GOptionEntry entries[] = {
	{ "include", 'I', 0, G_OPTION_ARG_FILENAME_ARRAY, &opt_includes, "Add DIR to the module search path", "DIR" },
	{ "std", 0, 0, G_OPTION_ARG_FILENAME, &opt_std, "Standard library directory", "DIR" },
	{ "verbose", 'v', 0, G_OPTION_ARG_NONE, &opt_verbose, "Report every rebuild and swap", NULL },
	{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Print the license (AGPLv3)", NULL },
	{ G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_FILENAME_ARRAY, &opt_rest, NULL, "FILE.tlw [ARGS...]" },
	G_OPTION_ENTRY_NULL
};

static const gchar *license_text =
	"tallow-watch - hot-reload a Tallow program\n"
	"Copyright (C) 2026  Zach Podbielniak\n\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n\n"
	"This program is distributed in the hope that it will be useful,\n"
	"but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
	"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
	"GNU Affero General Public License for more details.\n\n"
	"You should have received a copy of the GNU Affero General Public License\n"
	"along with this program.  If not, see <https://www.gnu.org/licenses/>.\n";

/* what the callbacks share */
typedef struct
{
	const gchar    *file;
	GMainLoop      *wait;
	gboolean        reloaded;
} Watch;

static void
on_reloaded(
	TallowModule   *module,
	guint           generation,
	gpointer        data
){
	Watch *w;

	w = data;
	if (opt_verbose)
		g_printerr("tallow: reloaded %s (generation %u, %s)\n", w->file, generation,
			tallow_module_get_from_cache(module) ? "cached" : "rebuilt");
	else
		g_printerr("tallow: reloaded %s\n", w->file);
	w->reloaded = TRUE;
	if (w->wait != NULL)
		g_main_loop_quit(w->wait);
}

static void
on_reload_failed(
	TallowModule   *module,
	GError         *error,
	gpointer        data
){
	Watch *w;

	(void)module;
	w = data;
	g_printerr("tallow: %s not reloaded:\n%s\n", w->file, error->message);
}

/* the first build failed: any change to FILE ends the wait for a retry */
static void
on_first_change(
	GFileMonitor       *monitor,
	GFile              *file,
	GFile              *other,
	GFileMonitorEvent   event,
	gpointer            data
){
	(void)monitor;
	(void)file;
	(void)other;
	if (event == G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT || event == G_FILE_MONITOR_EVENT_CREATED
			|| event == G_FILE_MONITOR_EVENT_CHANGED)
		g_main_loop_quit((GMainLoop *)data);
}

/* load FILE, waiting for an edit after every failed first build */
static TallowModule *
first_load(
	TallowCompiler *compiler,
	const gchar    *file
){
	g_autoptr(GFile) gfile = NULL;
	g_autoptr(GFileMonitor) mon = NULL;
	g_autoptr(GMainLoop) loop = NULL;

	gfile = g_file_new_for_path(file);
	loop = g_main_loop_new(NULL, FALSE);
	for (;;) {
		g_autoptr(GError) error = NULL;
		TallowModule *m;

		m = tallow_compiler_load_file(compiler, file, &error);
		if (m != NULL)
			return m;
		g_printerr("tallow: %s\ntallow: waiting for %s to change\n", error->message, file);
		if (mon == NULL) {
			mon = g_file_monitor_file(gfile, G_FILE_MONITOR_NONE, NULL, &error);
			if (mon == NULL) {
				g_printerr("tallow: cannot watch %s: %s\n", file, error->message);
				return NULL;
			}
			g_signal_connect(mon, "changed", G_CALLBACK(on_first_change), loop);
		}
		g_main_loop_run(loop);
		/* let the editor finish writing */
		g_usleep(100 * 1000);
	}
}

static gboolean
on_interrupt(
	gpointer    data
){
	(void)data;
	exit(130);
	return G_SOURCE_REMOVE;
}

int
main(
	int     argc,
	char  **argv
){
	g_autoptr(GOptionContext) ctx = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(TallowCompiler) compiler = NULL;
	g_autoptr(TallowModule) module = NULL;
	g_autoptr(GPtrArray) args = NULL;
	Watch w;
	guint i;

	ctx = g_option_context_new("- run a Tallow program, hot-reloading it as its sources change");
	g_option_context_add_main_entries(ctx, entries, NULL);
	g_option_context_set_strict_posix(ctx, TRUE);
	g_option_context_set_description(ctx,
		"`tallow run --watch FILE` runs this. The program is built reloadable; an edit to FILE or\n"
		"an import rebuilds it and swaps the new functions in on the program's main loop. A\n"
		"@gtype class whose layout changed refuses the reload and the old code keeps running.\n\n"
		"Examples:\n"
		"  tallow-watch app.tlw\n"
		"  tallow-watch -I src src/main.tlw --port 8080\n"
		"  tallow run --watch app.tlw\n");
	if (!g_option_context_parse(ctx, &argc, &argv, &error)) {
		g_printerr("tallow-watch: %s (try --help)\n", error->message);
		return 2;
	}
	if (opt_license) {
		fputs(license_text, stdout);
		return 0;
	}
	if (opt_rest == NULL || opt_rest[0] == NULL) {
		g_printerr("tallow-watch: FILE.tlw is required (try --help)\n");
		return 2;
	}

	compiler = tallow_compiler_new();
	tallow_compiler_set_reloadable(compiler, TRUE);
	if (opt_std != NULL)
		tallow_compiler_set_std_dir(compiler, opt_std);
	for (i = 0; opt_includes != NULL && opt_includes[i] != NULL; i++)
		tallow_compiler_add_include_dir(compiler, opt_includes[i]);
	g_unix_signal_add(SIGINT, on_interrupt, NULL);
	g_unix_signal_add(SIGTERM, on_interrupt, NULL);

	module = first_load(compiler, opt_rest[0]);
	if (module == NULL)
		return 1;
	w.file = opt_rest[0];
	w.wait = NULL;
	w.reloaded = FALSE;
	g_signal_connect(module, "reloaded", G_CALLBACK(on_reloaded), &w);
	g_signal_connect(module, "reload-failed", G_CALLBACK(on_reload_failed), &w);
	if (!tallow_module_watch(module, &error)) {
		g_printerr("tallow: %s\n", error->message);
		return 1;
	}
	args = g_ptr_array_new();
	for (i = 1; opt_rest[i] != NULL; i++)
		g_ptr_array_add(args, opt_rest[i]);

	/* run main; when it returns, wait for the next accepted build */
	for (;;) {
		g_autoptr(GMainLoop) loop = NULL;
		gint status;

		status = tallow_module_run_main(module, args, &error);
		fflush(stdout);
		if (status < 0 && error != NULL) {
			g_printerr("tallow: %s\n", error->message);
			g_clear_error(&error);
		}
		g_printerr("tallow: %s exited with status %d; waiting for changes (Ctrl-C to stop)\n", w.file, status);
		loop = g_main_loop_new(NULL, FALSE);
		w.wait = loop;
		w.reloaded = FALSE;
		while (!w.reloaded)
			g_main_loop_run(loop);
		w.wait = NULL;
	}
	return 0;
}
