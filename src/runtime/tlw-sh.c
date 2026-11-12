/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-sh.c - commands without a shell, and globbing.
 *
 * Pipelines run their stages one after another: each stage gets the
 * previous stage's complete stdout as its stdin. That keeps the runtime
 * simple and deterministic (no fd juggling); it suits scripting, where
 * outputs are bounded.
 */

#ifndef TALLOW_RT_COMPILATION
#define TALLOW_RT_COMPILATION
#endif
#include "tallow-rt.h"

#include <stdio.h>
#include <string.h>
#include <errno.h>

struct _TlwCmd
{
	GPtrArray  *stages;     /* of GPtrArray of gchar * (argv) */
	gchar      *in_file;
	gchar      *out_file;
	gboolean    out_append;
	gchar      *err_file;
	gboolean    err_append;
	gboolean    merge_err;
};

static void cmd_free(TlwCmd *cmd);

struct _TlwProc
{
	gint64      status;
	gchar      *out;
	gchar      *err;
};

void
tlw_cmd_free(
	TlwCmd         *cmd
){
	cmd_free(cmd);
}

TlwCmd *
tlw_cmd_new(
	void
){
	TlwCmd *cmd;

	cmd = g_new0(TlwCmd, 1);
	cmd->stages = g_ptr_array_new_with_free_func((GDestroyNotify)g_ptr_array_unref);
	g_ptr_array_add(cmd->stages, g_ptr_array_new_with_free_func(g_free));
	return cmd;
}

static void
cmd_free(
	TlwCmd *cmd
){
	if (cmd == NULL)
		return;
	g_ptr_array_unref(cmd->stages);
	g_free(cmd->in_file);
	g_free(cmd->out_file);
	g_free(cmd->err_file);
	g_free(cmd);
}

void
tlw_cmd_word(
	TlwCmd         *cmd,
	const gchar    *word
){
	GPtrArray *stage;

	stage = g_ptr_array_index(cmd->stages, cmd->stages->len - 1);
	g_ptr_array_add(stage, g_strdup(word != NULL ? word : ""));
}

void
tlw_cmd_pipe(
	TlwCmd         *cmd
){
	g_ptr_array_add(cmd->stages, g_ptr_array_new_with_free_func(g_free));
}

void
tlw_cmd_redirect(
	TlwCmd         *cmd,
	const gchar    *op,
	const gchar    *target
){
	if (g_strcmp0(op, "<") == 0) {
		g_free(cmd->in_file);
		cmd->in_file = g_strdup(target);
	} else if (g_strcmp0(op, ">") == 0 || g_strcmp0(op, ">>") == 0) {
		g_free(cmd->out_file);
		cmd->out_file = g_strdup(target);
		cmd->out_append = op[1] == '>';
	} else if (g_strcmp0(op, "2>") == 0 || g_strcmp0(op, "2>>") == 0) {
		g_free(cmd->err_file);
		cmd->err_file = g_strdup(target);
		cmd->err_append = op[2] == '>';
	} else if (g_strcmp0(op, "2>&1") == 0) {
		cmd->merge_err = TRUE;
	}
}

/*
 * write (or append) bytes to a file; failures become the error. Like the
 * shell's `>` it opens the path and writes in place (truncating first),
 * so device files such as /dev/null and FIFOs work: g_file_replace()
 * would write a temporary file beside the path and rename it over.
 */
static gboolean
put_file(
	const gchar    *path,
	GBytes         *bytes,
	gboolean        append,
	GError        **error
){
	FILE *f;
	gsize size;
	gconstpointer data;
	gboolean ok;
	int saved;

	f = fopen(path, append ? "ab" : "wb");
	if (f == NULL) {
		saved = errno;
		g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(saved), "cannot open %s: %s", path, g_strerror(saved));
		return FALSE;
	}
	size = 0;
	data = bytes != NULL ? g_bytes_get_data(bytes, &size) : NULL;
	ok = size == 0 || fwrite(data, 1, size, f) == size;
	saved = errno;
	if (fclose(f) != 0 && ok) {
		ok = FALSE;
		saved = errno;
	}
	if (!ok) {
		g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(saved), "cannot write %s: %s", path, g_strerror(saved));
		return FALSE;
	}
	return TRUE;
}

static gchar *
bytes_text(
	GBytes *bytes
){
	gsize size;
	gconstpointer data;

	if (bytes == NULL)
		return g_strdup("");
	data = g_bytes_get_data(bytes, &size);
	/* an empty GBytes may have no data at all */
	if (data == NULL || size == 0)
		return g_strdup("");
	return g_strndup((const gchar *)data, size);
}

/*
 * run: every stage in order. capture_out / capture_err keep the last
 * stage's streams (otherwise they are inherited unless redirected). The
 * status is the rightmost nonzero one (pipefail).
 */
static TlwProc *
run(
	TlwCmd     *cmd,
	gboolean    capture_out,
	gboolean    capture_err
){
	TlwProc *proc;
	g_autoptr(GBytes) input = NULL;
	g_autoptr(GBytes) last_out = NULL;
	g_autoptr(GBytes) last_err = NULL;
	guint i;

	/* what the program printed so far comes before the child's output */
	fflush(stdout);
	fflush(stderr);
	proc = g_new0(TlwProc, 1);
	if (cmd->in_file != NULL) {
		g_autoptr(GError) error = NULL;
		gchar *contents;
		gsize len;

		if (!g_file_get_contents(cmd->in_file, &contents, &len, &error)) {
			proc->status = 1;
			proc->out = g_strdup("");
			proc->err = g_strdup(error->message);
			return proc;
		}
		input = g_bytes_new_take(contents, len);
	}
	for (i = 0; i < cmd->stages->len; i++) {
		GPtrArray *argv;
		gboolean last;
		GSubprocessFlags flags;
		g_autoptr(GSubprocessLauncher) launcher = NULL;
		g_autoptr(GSubprocess) sub = NULL;
		g_autoptr(GError) error = NULL;
		g_autoptr(GBytes) out = NULL;
		g_autoptr(GBytes) err = NULL;
		gint64 status;

		argv = g_ptr_array_index(cmd->stages, i);
		last = i + 1 == cmd->stages->len;
		if (argv->len == 0)
			continue;
		flags = G_SUBPROCESS_FLAGS_NONE;
		if (input != NULL)
			flags |= G_SUBPROCESS_FLAGS_STDIN_PIPE;
		if (!last || capture_out || cmd->out_file != NULL)
			flags |= G_SUBPROCESS_FLAGS_STDOUT_PIPE;
		if (last && cmd->merge_err)
			flags |= G_SUBPROCESS_FLAGS_STDERR_MERGE;
		else if (capture_err || (last && cmd->err_file != NULL))
			flags |= G_SUBPROCESS_FLAGS_STDERR_PIPE;
		launcher = g_subprocess_launcher_new(flags);
		g_ptr_array_add(argv, NULL);
		sub = g_subprocess_launcher_spawnv(launcher, (const gchar * const *)argv->pdata, &error);
		g_ptr_array_remove_index(argv, argv->len - 1);
		if (sub == NULL) {
			proc->status = 127;
			g_bytes_unref(g_steal_pointer(&last_err));
			last_err = g_bytes_new(error->message, strlen(error->message));
			g_bytes_unref(g_steal_pointer(&input));
			continue;
		}
		if (!g_subprocess_communicate(sub, input, NULL, &out, &err, &error)) {
			proc->status = 1;
			g_bytes_unref(g_steal_pointer(&last_err));
			last_err = g_bytes_new(error->message, strlen(error->message));
			continue;
		}
		if (g_subprocess_get_if_exited(sub))
			status = g_subprocess_get_exit_status(sub);
		else
			status = 128 + g_subprocess_get_term_sig(sub);
		if (status != 0) {
			proc->status = status;
			if (err != NULL) {
				g_bytes_unref(g_steal_pointer(&last_err));
				last_err = g_bytes_ref(err);
			}
		} else if (last && err != NULL && last_err == NULL) {
			last_err = g_bytes_ref(err);
		}
		g_bytes_unref(g_steal_pointer(&input));
		if (last) {
			g_bytes_unref(g_steal_pointer(&last_out));
			last_out = g_steal_pointer(&out);
		} else {
			input = g_steal_pointer(&out);
		}
	}
	/* redirections of the pipeline's output */
	if (cmd->out_file != NULL) {
		g_autoptr(GError) error = NULL;

		if (!put_file(cmd->out_file, last_out, cmd->out_append, &error) && proc->status == 0) {
			proc->status = 1;
			g_bytes_unref(g_steal_pointer(&last_err));
			last_err = g_bytes_new(error->message, strlen(error->message));
		}
		g_bytes_unref(g_steal_pointer(&last_out));
	}
	if (cmd->err_file != NULL && !cmd->merge_err) {
		g_autoptr(GError) error = NULL;

		if (!put_file(cmd->err_file, last_err, cmd->err_append, &error) && proc->status == 0)
			proc->status = 1;
		g_bytes_unref(g_steal_pointer(&last_err));
	}
	proc->out = bytes_text(last_out);
	proc->err = bytes_text(last_err);
	return proc;
}

/* the first word of the first stage, for messages */
static const gchar *
cmd_name(
	TlwCmd *cmd
){
	GPtrArray *first;

	first = g_ptr_array_index(cmd->stages, 0);
	return first->len > 0 ? (const gchar *)g_ptr_array_index(first, 0) : "(empty)";
}

gchar *
tlw_cmd_output(
	TlwCmd         *cmd,
	GError        **error
){
	g_autoptr(TlwProc) proc = NULL;
	gsize n;

	proc = run(cmd, TRUE, TRUE);
	if (proc->status != 0) {
		g_set_error(error, TLW_ERROR, TLW_ERROR_COMMAND, "`%s` exited with status %" G_GINT64_FORMAT "%s%s",
			cmd_name(cmd), proc->status, proc->err[0] != '\0' ? ": " : "", g_strchomp(proc->err));
		cmd_free(cmd);
		return NULL;
	}
	cmd_free(cmd);
	/* like the shell: trailing newlines go */
	n = strlen(proc->out);
	while (n > 0 && proc->out[n - 1] == '\n')
		proc->out[--n] = '\0';
	return g_steal_pointer(&proc->out);
}

gboolean
tlw_cmd_status(
	TlwCmd         *cmd
){
	g_autoptr(TlwProc) proc = NULL;
	gboolean ok;

	proc = run(cmd, FALSE, FALSE);
	ok = proc->status == 0;
	if (proc->status == 127 && proc->err[0] != '\0')
		g_printerr("tallow: %s: %s\n", cmd_name(cmd), proc->err);
	cmd_free(cmd);
	return ok;
}

gboolean
tlw_cmd_check(
	TlwCmd         *cmd,
	GError        **error
){
	g_autoptr(TlwProc) proc = NULL;

	proc = run(cmd, FALSE, FALSE);
	if (proc->status != 0) {
		g_set_error(error, TLW_ERROR, TLW_ERROR_COMMAND, "`%s` exited with status %" G_GINT64_FORMAT "%s%s",
			cmd_name(cmd), proc->status, proc->err[0] != '\0' ? ": " : "", g_strchomp(proc->err));
		cmd_free(cmd);
		return FALSE;
	}
	cmd_free(cmd);
	return TRUE;
}

TlwProc *
tlw_cmd_run(
	TlwCmd         *cmd
){
	TlwProc *proc;

	proc = run(cmd, TRUE, TRUE);
	cmd_free(cmd);
	return proc;
}

gint64
tlw_proc_status(
	const TlwProc  *proc
){
	return proc->status;
}

const gchar *
tlw_proc_stdout(
	const TlwProc  *proc
){
	return proc->out;
}

const gchar *
tlw_proc_stderr(
	const TlwProc  *proc
){
	return proc->err;
}

void
tlw_proc_free(
	TlwProc        *proc
){
	if (proc == NULL)
		return;
	g_free(proc->out);
	g_free(proc->err);
	g_free(proc);
}

/* ---- globs ---- */

static gboolean match_here(const gchar *p, const gchar *s);

/* the alternatives of an extglob group `(a|b)` starting at p ('(');
 * *end receives the byte after ')' */
static GPtrArray *
alternatives(
	const gchar    *p,
	const gchar   **end
){
	GPtrArray *alts;
	const gchar *start;
	gint depth;

	alts = g_ptr_array_new_with_free_func(g_free);
	start = p + 1;
	depth = 0;
	for (p = p + 1; *p != '\0'; p++) {
		if (*p == '(')
			depth++;
		else if (*p == ')' && depth > 0)
			depth--;
		else if (*p == ')' || (*p == '|' && depth == 0)) {
			g_ptr_array_add(alts, g_strndup(start, (gsize)(p - start)));
			start = p + 1;
			if (*p == ')') {
				*end = p + 1;
				return alts;
			}
		}
	}
	*end = p;
	return alts;
}

/* a bracket expression at p ('['); *end receives the byte after ']' */
static gboolean
bracket(
	const gchar    *p,
	gchar           c,
	const gchar   **end
){
	gboolean neg;
	gboolean hit;

	p++;
	neg = *p == '!' || *p == '^';
	if (neg)
		p++;
	hit = FALSE;
	if (*p == ']') {
		hit = c == ']';
		p++;
	}
	while (*p != '\0' && *p != ']') {
		if (p[1] == '-' && p[2] != '\0' && p[2] != ']') {
			if (c >= p[0] && c <= p[2])
				hit = TRUE;
			p += 3;
		} else {
			if (c == *p)
				hit = TRUE;
			p++;
		}
	}
	*end = *p == ']' ? p + 1 : p;
	return hit != neg;
}

/* does s match pattern p entirely? */
static gboolean
match_here(
	const gchar    *p,
	const gchar    *s
){
	while (*p != '\0') {
		if ((*p == '@' || *p == '!') && p[1] == '(') {
			const gchar *rest;
			g_autoptr(GPtrArray) alts = alternatives(p + 1, &rest);
			gsize k;
			guint a;
			gsize len;

			len = strlen(s);
			/* try every split of s: the head must (not) match a group */
			for (k = 0; k <= len; k++) {
				g_autofree gchar *head = g_strndup(s, k);
				gboolean any;

				any = FALSE;
				for (a = 0; a < alts->len; a++) {
					if (match_here(g_ptr_array_index(alts, a), head))
						any = TRUE;
				}
				if ((*p == '@' && any) || (*p == '!' && !any)) {
					if (match_here(rest, s + k))
						return TRUE;
				}
			}
			return FALSE;
		}
		if (*p == '*') {
			while (*p == '*')
				p++;
			if (*p == '\0')
				return TRUE;
			for (; *s != '\0'; s++) {
				if (match_here(p, s))
					return TRUE;
			}
			return match_here(p, s);
		}
		if (*s == '\0')
			return FALSE;
		if (*p == '?') {
			p++;
			s++;
			continue;
		}
		if (*p == '[') {
			const gchar *after;

			if (!bracket(p, *s, &after))
				return FALSE;
			p = after;
			s++;
			continue;
		}
		if (*p == '\\' && p[1] != '\0')
			p++;
		if (*p != *s)
			return FALSE;
		p++;
		s++;
	}
	return *s == '\0';
}

gboolean
tlw_glob_match(
	const gchar    *pattern,
	const gchar    *name
){
	return match_here(pattern, name);
}

static gboolean
has_magic(
	const gchar *seg
){
	return strpbrk(seg, "*?[") != NULL || strstr(seg, "@(") != NULL || strstr(seg, "!(") != NULL;
}

static gchar *
join(
	const gchar    *base,
	const gchar    *name
){
	if (base == NULL)
		return g_strdup(name);
	if (g_str_has_suffix(base, "/"))
		return g_strconcat(base, name, NULL);
	return g_strconcat(base, "/", name, NULL);
}

/* the entries of dir (NULL: the current directory), sorted */
static GPtrArray *
entries(
	const gchar *dir
){
	GPtrArray *names;
	GDir *d;
	const gchar *e;

	names = g_ptr_array_new_with_free_func(g_free);
	d = g_dir_open(dir != NULL ? dir : ".", 0, NULL);
	if (d == NULL)
		return names;
	while ((e = g_dir_read_name(d)) != NULL)
		g_ptr_array_add(names, g_strdup(e));
	g_dir_close(d);
	return names;
}

static void
walk(
	const gchar    *base,
	gchar         **segs,
	guint           i,
	GHashTable     *seen,
	GPtrArray      *out
){
	const gchar *seg;
	guint k;

	if (segs[i] == NULL) {
		if (base != NULL && !g_hash_table_contains(seen, base)) {
			g_hash_table_add(seen, g_strdup(base));
			g_ptr_array_add(out, g_strdup(base));
		}
		return;
	}
	seg = segs[i];
	if (seg[0] == '\0') {
		walk(base, segs, i + 1, seen, out);
		return;
	}
	if (g_strcmp0(seg, "**") == 0) {
		g_autoptr(GPtrArray) names = entries(base);

		/* zero directories, then one more level of them */
		walk(base, segs, i + 1, seen, out);
		for (k = 0; k < names->len; k++) {
			const gchar *n = g_ptr_array_index(names, k);
			g_autofree gchar *path = join(base, n);

			if (n[0] != '.' && g_file_test(path, G_FILE_TEST_IS_DIR) && !g_file_test(path, G_FILE_TEST_IS_SYMLINK))
				walk(path, segs, i, seen, out);
		}
		return;
	}
	if (!has_magic(seg)) {
		g_autofree gchar *path = join(base, seg);

		if (g_file_test(path, G_FILE_TEST_EXISTS))
			walk(path, segs, i + 1, seen, out);
		return;
	}
	{
		g_autoptr(GPtrArray) names = entries(base);

		for (k = 0; k < names->len; k++) {
			const gchar *n = g_ptr_array_index(names, k);
			g_autofree gchar *path = NULL;

			if (n[0] == '.' && seg[0] != '.')
				continue;
			if (!match_here(seg, n))
				continue;
			path = join(base, n);
			if (segs[i + 1] != NULL && !g_file_test(path, G_FILE_TEST_IS_DIR))
				continue;
			walk(path, segs, i + 1, seen, out);
		}
	}
}

static gint
cmp_paths(
	gconstpointer   a,
	gconstpointer   b
){
	return strcmp(*(const gchar * const *)a, *(const gchar * const *)b);
}

GPtrArray *
tlw_glob(
	const gchar    *pattern
){
	GPtrArray *out;
	g_auto(GStrv) segs = NULL;
	g_autoptr(GHashTable) seen = NULL;

	out = g_ptr_array_new_with_free_func(g_free);
	if (pattern == NULL || pattern[0] == '\0')
		return out;
	seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	segs = g_strsplit(pattern, "/", -1);
	if (pattern[0] == '/')
		walk("/", segs, 1, seen, out);
	else
		walk(NULL, segs, 0, seen, out);
	g_ptr_array_sort(out, cmp_paths);
	return out;
}
