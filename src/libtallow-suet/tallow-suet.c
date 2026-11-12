/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tallow-suet.c - TallowSuet: Tallow on the suet bytecode VM as a GObject.
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 *
 * The VM, its compiler and its driver are Tallow code under
 * src/compiler/suet/; lib.tlw is rendered with -H into tlwsuet.c /
 * tlwsuet.h and exposes tlwsuet_run(), tlwsuet_disassemble() and the REPL
 * session functions. This file keeps the host's settings (standard
 * library, module path, limits, sandbox) and turns outcomes into GErrors.
 * Nothing a program does aborts the host: panics, limits and denied
 * requests come back as errors.
 */

#include "tallow-suet.h"
#include "tlwsuet.h"

#include <string.h>

struct _TallowSuet
{
	GObject          parent_instance;
	gchar           *std_dir;
	GPtrArray       *includes;
	gint64           max_steps;
	gint64           max_memory;
	gint64           max_depth;
	gboolean         sandbox;
	GPtrArray       *caps;
	GPtrArray       *gir_allow;
	/* the REPL session of tallow_suet_eval(), made on first use */
	SuetReplSession *session;
	SuetVmVm        *machine;
};

G_DEFINE_FINAL_TYPE(TallowSuet, tallow_suet, G_TYPE_OBJECT)
G_DEFINE_QUARK(tallow-suet-error-quark, tallow_suet_error)

enum
{
	PROP_0,
	PROP_STD_DIR,
	PROP_MAX_STEPS,
	PROP_MAX_MEMORY,
	PROP_MAX_DEPTH,
	PROP_SANDBOX,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

/* drop the REPL session (settings changed, or reset) */
static void
drop_session(
	TallowSuet *self
){
	g_clear_pointer(&self->session, suet_repl_session_free);
	g_clear_pointer(&self->machine, suet_vm_vm_free);
}

static void
tallow_suet_finalize(
	GObject    *object
){
	TallowSuet *self;

	self = TALLOW_SUET(object);
	drop_session(self);
	g_free(self->std_dir);
	g_ptr_array_unref(self->includes);
	g_ptr_array_unref(self->caps);
	g_ptr_array_unref(self->gir_allow);
	G_OBJECT_CLASS(tallow_suet_parent_class)->finalize(object);
}

static void
tallow_suet_get_property(
	GObject        *object,
	guint           prop_id,
	GValue         *value,
	GParamSpec     *pspec
){
	TallowSuet *self;

	self = TALLOW_SUET(object);
	switch (prop_id) {
	case PROP_STD_DIR:
		g_value_set_string(value, self->std_dir);
		break;
	case PROP_MAX_STEPS:
		g_value_set_int64(value, self->max_steps);
		break;
	case PROP_MAX_MEMORY:
		g_value_set_int64(value, self->max_memory);
		break;
	case PROP_MAX_DEPTH:
		g_value_set_int64(value, self->max_depth);
		break;
	case PROP_SANDBOX:
		g_value_set_boolean(value, self->sandbox);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
	}
}

static void
tallow_suet_set_property(
	GObject        *object,
	guint           prop_id,
	const GValue   *value,
	GParamSpec     *pspec
){
	TallowSuet *self;

	self = TALLOW_SUET(object);
	switch (prop_id) {
	case PROP_STD_DIR:
		tallow_suet_set_std_dir(self, g_value_get_string(value));
		break;
	case PROP_MAX_STEPS:
		tallow_suet_set_max_steps(self, g_value_get_int64(value));
		break;
	case PROP_MAX_MEMORY:
		tallow_suet_set_max_memory(self, g_value_get_int64(value));
		break;
	case PROP_MAX_DEPTH:
		tallow_suet_set_max_depth(self, g_value_get_int64(value));
		break;
	case PROP_SANDBOX:
		tallow_suet_set_sandbox(self, g_value_get_boolean(value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
	}
}

static void
tallow_suet_class_init(
	TallowSuetClass    *klass
){
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->finalize = tallow_suet_finalize;
	object_class->get_property = tallow_suet_get_property;
	object_class->set_property = tallow_suet_set_property;

	/**
	 * TallowSuet:std-dir:
	 *
	 * The standard library directory (the one holding tallow/prelude.tlw).
	 */
	props[PROP_STD_DIR] = g_param_spec_string("std-dir", NULL, NULL, NULL,
		G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
	/**
	 * TallowSuet:max-steps:
	 *
	 * Stop a program after this many instructions (0: no limit).
	 */
	props[PROP_MAX_STEPS] = g_param_spec_int64("max-steps", NULL, NULL, 0, G_MAXINT64, 0,
		G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
	/**
	 * TallowSuet:max-memory:
	 *
	 * Stop a program whose heap grows past this many bytes, as the VM
	 * estimates them (0: no limit).
	 */
	props[PROP_MAX_MEMORY] = g_param_spec_int64("max-memory", NULL, NULL, 0, G_MAXINT64, 0,
		G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
	/**
	 * TallowSuet:max-depth:
	 *
	 * Stop a program past this many nested calls (0: no limit).
	 */
	props[PROP_MAX_DEPTH] = g_param_spec_int64("max-depth", NULL, NULL, 0, G_MAXINT64, 100000,
		G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
	/**
	 * TallowSuet:sandbox:
	 *
	 * Grant no capabilities (fs, net, exec, env) and no C functions outside
	 * the standard library, except what tallow_suet_allow_capability() adds.
	 */
	props[PROP_SANDBOX] = g_param_spec_boolean("sandbox", NULL, NULL, FALSE,
		G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
	g_object_class_install_properties(object_class, N_PROPS, props);
}

static void
tallow_suet_init(
	TallowSuet *self
){
	self->std_dir = g_file_test(TLW_DEV_STD_DIR, G_FILE_TEST_IS_DIR) ? g_strdup(TLW_DEV_STD_DIR) : g_strdup(TLW_STD_DIR);
	self->includes = g_ptr_array_new_with_free_func(g_free);
	self->caps = g_ptr_array_new_with_free_func(g_free);
	self->gir_allow = g_ptr_array_new_with_free_func(g_free);
	self->max_depth = 100000;
}

/**
 * tallow_suet_new:
 *
 * A VM host with no limits and every capability granted (like the C
 * backend); restrict it with the limit properties, #TallowSuet:sandbox
 * and tallow_suet_allow_gir().
 *
 * Returns: (transfer full): a new #TallowSuet
 */
TallowSuet *
tallow_suet_new(
	void
){
	return g_object_new(TALLOW_TYPE_SUET, NULL);
}

/**
 * tallow_suet_get_std_dir:
 * @self: a #TallowSuet
 *
 * Returns: (transfer none): the standard library directory
 */
const gchar *
tallow_suet_get_std_dir(
	TallowSuet *self
){
	g_return_val_if_fail(TALLOW_IS_SUET(self), NULL);
	return self->std_dir;
}

/**
 * tallow_suet_set_std_dir:
 * @self: a #TallowSuet
 * @dir: the standard library directory
 */
void
tallow_suet_set_std_dir(
	TallowSuet     *self,
	const gchar    *dir
){
	g_return_if_fail(TALLOW_IS_SUET(self));
	g_return_if_fail(dir != NULL);
	if (g_strcmp0(self->std_dir, dir) == 0)
		return;
	g_free(self->std_dir);
	self->std_dir = g_strdup(dir);
	drop_session(self);
	g_object_notify_by_pspec(G_OBJECT(self), props[PROP_STD_DIR]);
}

/**
 * tallow_suet_add_include_dir:
 * @self: a #TallowSuet
 * @dir: a directory to search for imported modules
 */
void
tallow_suet_add_include_dir(
	TallowSuet     *self,
	const gchar    *dir
){
	g_return_if_fail(TALLOW_IS_SUET(self));
	g_return_if_fail(dir != NULL);
	g_ptr_array_add(self->includes, g_strdup(dir));
	drop_session(self);
}

/**
 * tallow_suet_get_max_steps:
 * @self: a #TallowSuet
 *
 * Returns: the instruction limit (0: none)
 */
gint64
tallow_suet_get_max_steps(
	TallowSuet *self
){
	g_return_val_if_fail(TALLOW_IS_SUET(self), 0);
	return self->max_steps;
}

/**
 * tallow_suet_set_max_steps:
 * @self: a #TallowSuet
 * @steps: the instruction limit (0: none)
 */
void
tallow_suet_set_max_steps(
	TallowSuet *self,
	gint64      steps
){
	g_return_if_fail(TALLOW_IS_SUET(self));
	if (self->max_steps == steps)
		return;
	self->max_steps = steps;
	drop_session(self);
	g_object_notify_by_pspec(G_OBJECT(self), props[PROP_MAX_STEPS]);
}

/**
 * tallow_suet_get_max_memory:
 * @self: a #TallowSuet
 *
 * Returns: the heap limit in bytes (0: none)
 */
gint64
tallow_suet_get_max_memory(
	TallowSuet *self
){
	g_return_val_if_fail(TALLOW_IS_SUET(self), 0);
	return self->max_memory;
}

/**
 * tallow_suet_set_max_memory:
 * @self: a #TallowSuet
 * @bytes: the heap limit (0: none)
 */
void
tallow_suet_set_max_memory(
	TallowSuet *self,
	gint64      bytes
){
	g_return_if_fail(TALLOW_IS_SUET(self));
	if (self->max_memory == bytes)
		return;
	self->max_memory = bytes;
	drop_session(self);
	g_object_notify_by_pspec(G_OBJECT(self), props[PROP_MAX_MEMORY]);
}

/**
 * tallow_suet_get_max_depth:
 * @self: a #TallowSuet
 *
 * Returns: the call depth limit (0: none)
 */
gint64
tallow_suet_get_max_depth(
	TallowSuet *self
){
	g_return_val_if_fail(TALLOW_IS_SUET(self), 0);
	return self->max_depth;
}

/**
 * tallow_suet_set_max_depth:
 * @self: a #TallowSuet
 * @depth: the call depth limit (0: none)
 */
void
tallow_suet_set_max_depth(
	TallowSuet *self,
	gint64      depth
){
	g_return_if_fail(TALLOW_IS_SUET(self));
	if (self->max_depth == depth)
		return;
	self->max_depth = depth;
	drop_session(self);
	g_object_notify_by_pspec(G_OBJECT(self), props[PROP_MAX_DEPTH]);
}

/**
 * tallow_suet_get_sandbox:
 * @self: a #TallowSuet
 *
 * Returns: whether only the capabilities allowed explicitly are granted
 */
gboolean
tallow_suet_get_sandbox(
	TallowSuet *self
){
	g_return_val_if_fail(TALLOW_IS_SUET(self), FALSE);
	return self->sandbox;
}

/**
 * tallow_suet_set_sandbox:
 * @self: a #TallowSuet
 * @sandbox: grant only what tallow_suet_allow_capability() allows
 */
void
tallow_suet_set_sandbox(
	TallowSuet *self,
	gboolean    sandbox
){
	g_return_if_fail(TALLOW_IS_SUET(self));
	sandbox = sandbox != FALSE;
	if (self->sandbox == sandbox)
		return;
	self->sandbox = sandbox;
	drop_session(self);
	g_object_notify_by_pspec(G_OBJECT(self), props[PROP_SANDBOX]);
}

/**
 * tallow_suet_allow_capability:
 * @self: a #TallowSuet
 * @capability: a capability as the runtime spells a `uses` entry:
 *   "fs[:DIR]" (read and write under DIR), "fs.read[:DIR]",
 *   "fs.write[:DIR]", "net[:PORT]", "net.connect[:PORT]",
 *   "net.bind[:PORT]", "exec[:PATH]", "env" or "env:NAME", "ffi", "gui"
 *
 * Grants a capability. Granting any turns the sandbox on: everything not
 * granted is refused. A program that declares its own capabilities
 * (`uses ...;`) is checked against both sets: the host's narrows the
 * program's, it never widens it.
 */
void
tallow_suet_allow_capability(
	TallowSuet     *self,
	const gchar    *capability
){
	g_return_if_fail(TALLOW_IS_SUET(self));
	g_return_if_fail(capability != NULL);
	g_ptr_array_add(self->caps, g_strdup(capability));
	drop_session(self);
}

/**
 * tallow_suet_allow_gir:
 * @self: a #TallowSuet
 * @pattern: "Ns", "Ns.*" or "Ns.function_name"
 *
 * Adds to the GIR allowlist. With an empty list every namespace is
 * allowed; once anything is listed, GIR calls outside the list are refused.
 */
void
tallow_suet_allow_gir(
	TallowSuet     *self,
	const gchar    *pattern
){
	g_return_if_fail(TALLOW_IS_SUET(self));
	g_return_if_fail(pattern != NULL);
	g_ptr_array_add(self->gir_allow, g_strdup(pattern));
	drop_session(self);
}

/* a run's outcome as the return value and error of the public API */
static gboolean
take_result(
	TlwsuetRunResult_  *r,
	gint               *exit_status,
	GError            **error
){
	gboolean ok;

	ok = FALSE;
	if (g_strcmp0(r->how, "exit") == 0) {
		if (exit_status != NULL)
			*exit_status = (gint)r->code;
		ok = TRUE;
	} else if (g_strcmp0(r->how, "compile") == 0) {
		g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_COMPILE,
			r->report[0] != '\0' ? r->report : r->msg);
	} else if (g_strcmp0(r->how, "unsupported") == 0) {
		g_set_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_UNSUPPORTED, "%s:\n%s", r->msg, r->report);
	} else if (g_strcmp0(r->how, "panic") == 0) {
		g_set_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_PANIC, "panic: %s", r->msg);
	} else if (g_strcmp0(r->how, "limit") == 0) {
		g_set_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_LIMIT, "%s", r->msg);
	} else if (g_strcmp0(r->how, "denied") == 0) {
		g_set_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_DENIED, "sandbox: denied %s", r->msg);
	} else if (g_strcmp0(r->how, "failed") == 0) {
		g_set_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_FAILED, "%s", r->msg);
	} else {
		g_set_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_CALL, "%s", r->msg);
	}
	tlwsuet_run_result_free(r);
	return ok;
}

/* argv as a [str]; the program's name first */
static GPtrArray *
args_array(
	const gchar            *name,
	const gchar * const    *argv
){
	GPtrArray *a;
	guint i;

	a = g_ptr_array_new_with_free_func(g_free);
	if (argv == NULL || argv[0] == NULL) {
		g_ptr_array_add(a, g_strdup(name));
		return a;
	}
	for (i = 0; argv[i] != NULL; i++)
		g_ptr_array_add(a, g_strdup(argv[i]));
	return a;
}

static gboolean
run(
	TallowSuet             *self,
	const gchar            *path,
	const gchar            *source,
	const gchar * const    *argv,
	gint                   *exit_status,
	GError                **error
){
	g_autoptr(GPtrArray) args = NULL;
	TlwsuetRunResult_ *r;

	args = args_array(path, argv);
	r = tlwsuet_run(path, source != NULL ? source : "", source != NULL, self->std_dir, self->includes, args,
		self->max_steps, self->max_memory, self->max_depth, self->gir_allow, self->sandbox, self->caps,
		!self->sandbox);
	return take_result(r, exit_status, error);
}

/**
 * tallow_suet_run_file:
 * @self: a #TallowSuet
 * @path: a Tallow program
 * @argv: (nullable) (array zero-terminated=1): its arguments, the program's
 *   name first (%NULL: just @path)
 * @exit_status: (out) (optional): its exit status
 * @error: return location for a #TallowSuetError
 *
 * Checks, compiles and runs the program on the VM under this host's
 * limits and sandbox. Its output goes to the process's stdout and stderr.
 *
 * Returns: %TRUE when it ran to an end (its exit status set)
 */
gboolean
tallow_suet_run_file(
	TallowSuet             *self,
	const gchar            *path,
	const gchar * const    *argv,
	gint                   *exit_status,
	GError                **error
){
	g_return_val_if_fail(TALLOW_IS_SUET(self), FALSE);
	g_return_val_if_fail(path != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);
	return run(self, path, NULL, argv, exit_status, error);
}

/**
 * tallow_suet_run_source:
 * @self: a #TallowSuet
 * @name: a file name for the program (diagnostics, relative imports)
 * @source: the program's text
 * @argv: (nullable) (array zero-terminated=1): its arguments, the program's
 *   name first (%NULL: just @name)
 * @exit_status: (out) (optional): its exit status
 * @error: return location for a #TallowSuetError
 *
 * Like tallow_suet_run_file() for text that never had a file.
 *
 * Returns: %TRUE when it ran to an end (its exit status set)
 */
gboolean
tallow_suet_run_source(
	TallowSuet             *self,
	const gchar            *name,
	const gchar            *source,
	const gchar * const    *argv,
	gint                   *exit_status,
	GError                **error
){
	g_return_val_if_fail(TALLOW_IS_SUET(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);
	g_return_val_if_fail(source != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);
	return run(self, name, source, argv, exit_status, error);
}

/**
 * tallow_suet_disassemble:
 * @self: a #TallowSuet
 * @path: a Tallow program
 * @source: (nullable): its text, standing in for the file
 * @error: return location for a #TallowSuetError
 *
 * Returns: (transfer full) (nullable): the bytecode listing, one
 *   instruction per line, or %NULL when the program has errors
 */
gchar *
tallow_suet_disassemble(
	TallowSuet     *self,
	const gchar    *path,
	const gchar    *source,
	GError        **error
){
	TlwsuetRunResult_ *r;
	gchar *out;

	g_return_val_if_fail(TALLOW_IS_SUET(self), NULL);
	g_return_val_if_fail(path != NULL, NULL);
	r = tlwsuet_disassemble(path, source != NULL ? source : "", source != NULL, self->std_dir, self->includes);
	if (g_strcmp0(r->how, "exit") != 0) {
		g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_COMPILE, r->report);
		tlwsuet_run_result_free(r);
		return NULL;
	}
	out = g_steal_pointer(&r->msg);
	tlwsuet_run_result_free(r);
	return out;
}

/**
 * tallow_suet_eval:
 * @self: a #TallowSuet
 * @input: a statement, an expression (its value is printed) or items
 *   (fn, struct, type, import, ...)
 * @error: return location for a #TallowSuetError
 *
 * The REPL: evaluates one input in this host's session, which keeps the
 * items and bindings of every earlier input that succeeded. Changing a
 * setting, or tallow_suet_reset(), starts a new session.
 *
 * Returns: %TRUE when the input checked and ran
 */
gboolean
tallow_suet_eval(
	TallowSuet     *self,
	const gchar    *input,
	GError        **error
){
	g_return_val_if_fail(TALLOW_IS_SUET(self), FALSE);
	g_return_val_if_fail(input != NULL, FALSE);
	if (self->session == NULL) {
		self->session = tlwsuet_session_new(self->std_dir, self->includes, self->max_steps, self->max_memory,
			self->max_depth, self->gir_allow, self->sandbox, self->caps, !self->sandbox);
		self->session->quiet = TRUE;
		self->machine = tlwsuet_machine_new();
	}
	self->machine = tlwsuet_session_eval(self->session, g_steal_pointer(&self->machine), input);
	if (!self->session->ok) {
		g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_FAILED, self->session->error_);
		return FALSE;
	}
	return TRUE;
}

/**
 * tallow_suet_reset:
 * @self: a #TallowSuet
 *
 * Forgets the REPL session: items, bindings and values.
 */
void
tallow_suet_reset(
	TallowSuet *self
){
	g_return_if_fail(TALLOW_IS_SUET(self));
	drop_session(self);
}
