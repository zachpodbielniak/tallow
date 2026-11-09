/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * main.c - tallow0, the stage-0 bootstrap compiler.
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 *
 * tallow0 compiles the Tallow subset (docs/compiler/subset.org) to one
 * gnu89 C file. It exists to build tallowc, the real compiler written in
 * Tallow; see docs/compiler/bootstrap.org.
 */

#include "tlw0-common.h"
#include "tlw0-check.h"
#include "tlw0-emit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const gchar *license_text =
	"tallow0 - stage-0 bootstrap compiler for Tallow\n"
	"Copyright (C) 2026  Zach Podbielniak\n"
	"\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n"
	"\n"
	"This program is distributed in the hope that it will be useful,\n"
	"but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
	"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
	"GNU Affero General Public License for more details.\n"
	"\n"
	"You should have received a copy of the GNU Affero General Public License\n"
	"along with this program.  If not, see <https://www.gnu.org/licenses/>.\n";

static const gchar *examples_text =
	"Examples:\n"
	"  tallow0 hello.tlw -o hello.c\n"
	"      render hello.tlw (and every module it imports) to hello.c\n"
	"  tallow0 -I compiler compiler/tallowc/main.tlw -o build/tallowc.c\n"
	"      add a module search directory\n"
	"  tallow0 --check hello.tlw\n"
	"      type-check only, write nothing\n"
	"  tallow0 --no-line hello.tlw\n"
	"      print C without #line directives (stable output for goldens)\n"
	"  gcc -std=gnu89 hello.c $(pkg-config --cflags --libs tallow-rt-1.0) -o hello\n"
	"      build the rendered C\n"
	"\n"
	"TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.";

int
main(
	int     argc,
	char  **argv
){
	g_autoptr(GOptionContext) ctx = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) includes = NULL;
	g_auto(GStrv) files = NULL;
	g_autofree gchar *output = NULL;
	g_autofree gchar *std_dir = NULL;
	gboolean show_version;
	gboolean show_license;
	gboolean check_only;
	gboolean no_line;
	gboolean no_prelude;
	Tlw0Arena *arena;
	Tlw0Diag diag;
	Tlw0Program *prog;
	gint status;
	guint i;
	GOptionEntry entries[] = {
		{ "output", 'o', 0, G_OPTION_ARG_FILENAME, NULL, "Write C to FILE (default: stdout)", "FILE" },
		{ "include", 'I', 0, G_OPTION_ARG_FILENAME_ARRAY, NULL, "Add DIR to the module search path", "DIR" },
		{ "std", 0, 0, G_OPTION_ARG_FILENAME, NULL, "Standard library directory (default: built-in)", "DIR" },
		{ "check", 'c', 0, G_OPTION_ARG_NONE, NULL, "Type-check only; write nothing", NULL },
		{ "no-line", 0, 0, G_OPTION_ARG_NONE, NULL, "Do not emit #line directives", NULL },
		{ "no-prelude", 0, 0, G_OPTION_ARG_NONE, NULL, "Do not load tallow.prelude", NULL },
		{ "version", 'V', 0, G_OPTION_ARG_NONE, NULL, "Print the version and exit", NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, NULL, "Print the license (AGPLv3) and exit", NULL },
		{ G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_FILENAME_ARRAY, NULL, NULL, "FILE.tlw" },
		{ NULL, 0, 0, G_OPTION_ARG_NONE, NULL, NULL, NULL }
	};

	show_version = FALSE;
	show_license = FALSE;
	check_only = FALSE;
	no_line = FALSE;
	no_prelude = FALSE;
	entries[0].arg_data = &output;
	entries[1].arg_data = &includes;
	entries[2].arg_data = &std_dir;
	entries[3].arg_data = &check_only;
	entries[4].arg_data = &no_line;
	entries[5].arg_data = &no_prelude;
	entries[6].arg_data = &show_version;
	entries[7].arg_data = &show_license;
	entries[8].arg_data = &files;

	ctx = g_option_context_new("FILE.tlw - the Tallow stage-0 bootstrap compiler");
	g_option_context_set_summary(ctx,
		"Compile a Tallow program written in the stage-0 subset to one gnu89 C file.");
	g_option_context_set_description(ctx, examples_text);
	g_option_context_add_main_entries(ctx, entries, NULL);
	if (!g_option_context_parse(ctx, &argc, &argv, &error)) {
		fprintf(stderr, "tallow0: %s\n", error->message);
		return 2;
	}
	if (show_version) {
		printf("tallow0 %s (%s)\n", TLW_VERSION_STRING, TLW_GIT_SHA);
		return 0;
	}
	if (show_license) {
		fputs(license_text, stdout);
		return 0;
	}
	if (files == NULL || g_strv_length(files) != 1) {
		fprintf(stderr, "tallow0: exactly one root FILE.tlw is required (try --help)\n");
		return 2;
	}

	arena = tlw0_arena_new();
	tlw0_diag_init(&diag);
	prog = tlw0_program_new(arena, &diag);
	for (i = 0; includes != NULL && includes[i] != NULL; i++)
		tlw0_program_add_search_dir(prog, includes[i]);
	/* standard library: explicit, else the source tree, else installed */
	if (std_dir != NULL)
		tlw0_program_add_search_dir(prog, std_dir);
	else if (g_file_test(TLW_DEV_STD_DIR, G_FILE_TEST_IS_DIR))
		tlw0_program_add_search_dir(prog, TLW_DEV_STD_DIR);
	else
		tlw0_program_add_search_dir(prog, TLW_STD_DIR);

	status = 0;
	if (!tlw0_program_load(prog, files[0], !no_prelude) || !tlw0_program_check(prog)) {
		fputs(diag.out->str, stderr);
		if (diag.errors > diag.limit)
			fprintf(stderr, "tallow0: %u more errors not shown\n", diag.errors - diag.limit);
		fprintf(stderr, "tallow0: %u error%s\n", diag.errors, diag.errors == 1 ? "" : "s");
		status = 1;
	} else if (!check_only) {
		g_autofree gchar *c = NULL;
		Tlw0EmitOptions opts;

		opts.line_directives = !no_line;
		opts.out_name = output != NULL ? output : "<stdout>";
		c = tlw0_emit_program(prog, &opts);
		if (output != NULL) {
			if (!g_file_set_contents_full(output, c, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0644, &error)) {
				fprintf(stderr, "tallow0: cannot write %s: %s\n", output, error->message);
				status = 1;
			}
		} else {
			fputs(c, stdout);
		}
	}
	tlw0_program_free(prog);
	tlw0_diag_clear(&diag);
	tlw0_arena_free(arena);
	return status;
}
