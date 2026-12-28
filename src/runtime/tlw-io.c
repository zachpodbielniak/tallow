/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-io.c - printing, files and environment.
 */

#ifndef TALLOW_RT_COMPILATION
#define TALLOW_RT_COMPILATION
#endif
#include "tallow-rt.h"

#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <glib/gstdio.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <stdlib.h>
#endif

void
tlw_print(
	const gchar    *s
){
	fputs(s, stdout);
	fputc('\n', stdout);
}

void
tlw_printerr(
	const gchar    *s
){
	/* keep ordering sane when stdout and stderr share a terminal */
	fflush(stdout);
	fputs(s, stderr);
	fputc('\n', stderr);
}

void
tlw_write(
	const gchar    *s
){
	fputs(s, stdout);
}

void
tlw_write_err(
	const gchar    *s
){
	fflush(stdout);
	fputs(s, stderr);
}

gchar *
tlw_file_read(
	const gchar    *path,
	GError        **error
){
	gchar *contents;

	contents = NULL;
	if (!g_file_get_contents(path, &contents, NULL, error))
		return NULL;
	return contents;
}

gboolean
tlw_file_write(
	const gchar    *path,
	const gchar    *contents,
	GError        **error
){
	return g_file_set_contents_full(path, contents, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0644, error);
}

gboolean
tlw_file_exists(
	const gchar    *path
){
	return g_file_test(path, G_FILE_TEST_EXISTS);
}

gboolean
tlw_dir_exists(
	const gchar    *path
){
	return g_file_test(path, G_FILE_TEST_IS_DIR);
}

gboolean
tlw_mkdir_p(
	const gchar    *path,
	GError        **error
){
	int saved;

	if (g_mkdir_with_parents(path, 0755) == 0)
		return TRUE;
	saved = errno;
	g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(saved),
		"cannot create directory %s: %s", path, g_strerror(saved));
	return FALSE;
}

const gchar *
tlw_getenv(
	const gchar    *name
){
	return g_getenv(name);
}

gchar *
tlw_read_stdin(
	GError        **error
){
	GString *out;
	gchar buf[4096];
	gsize n;

	out = g_string_new(NULL);
	while ((n = fread(buf, 1, sizeof(buf), stdin)) > 0)
		g_string_append_len(out, buf, (gssize)n);
	if (ferror(stdin)) {
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "cannot read stdin");
		g_string_free(out, TRUE);
		return NULL;
	}
	return g_string_free_and_steal(out);
}

gboolean
tlw_run_command(
	GPtrArray      *argv,
	gint64         *out_result,
	GError        **error
){
	g_autoptr(GSubprocess) proc = NULL;
	g_autoptr(GPtrArray) v = NULL;
	guint i;

	if (argv->len == 0) {
		g_set_error_literal(error, TLW_ERROR, TLW_ERROR_COMMAND, "empty command");
		return FALSE;
	}
	fflush(stdout);
	fflush(stderr);
	/* a NULL-terminated copy of the vector */
	v = g_ptr_array_sized_new(argv->len + 1);
	for (i = 0; i < argv->len; i++)
		g_ptr_array_add(v, g_ptr_array_index(argv, i));
	g_ptr_array_add(v, NULL);
	/* stdin is inherited too (GSubprocess defaults it to /dev/null), like system() */
	proc = g_subprocess_newv((const gchar * const *)v->pdata, G_SUBPROCESS_FLAGS_STDIN_INHERIT, error);
	if (proc == NULL)
		return FALSE;
	if (!g_subprocess_wait(proc, NULL, error))
		return FALSE;
	if (g_subprocess_get_if_exited(proc))
		*out_result = g_subprocess_get_exit_status(proc);
	else if (g_subprocess_get_if_signaled(proc))
		*out_result = 128 + g_subprocess_get_term_sig(proc);
	else
		*out_result = 1;
	return TRUE;
}

gint
tlw_application_run(
	GApplication   *app,
	GPtrArray      *args
){
	g_autofree gchar **argv = NULL;
	guint i;

	g_return_val_if_fail(G_IS_APPLICATION(app), 1);
	/* a NULL-terminated copy of the pointers; the strings stay in @args */
	argv = g_new0(gchar *, args->len + 1);
	for (i = 0; i < args->len; i++)
		argv[i] = (gchar *)g_ptr_array_index(args, i);
	return g_application_run(app, (gint)args->len, argv);
}

gchar *
tlw_self_exe(
	void
){
#ifdef __APPLE__
	g_autofree gchar *path = NULL;
	gchar *resolved;
	gchar *exe;
	guint32 size;

	/* the first call only asks for the size; the path may be relative or
	 * a symbolic link, so realpath() finishes it */
	size = 0;
	(void)_NSGetExecutablePath(NULL, &size);
	path = g_malloc(size);
	if (_NSGetExecutablePath(path, &size) != 0)
		return NULL;
	resolved = realpath(path, NULL);
	if (resolved == NULL)
		return NULL;
	exe = g_strdup(resolved);
	free(resolved);
	return exe;
#else
	return g_file_read_link("/proc/self/exe", NULL);
#endif
}
