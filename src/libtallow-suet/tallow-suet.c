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
 *
 * The host bindings (0.23) are here too: host modules (source the
 * program can import), host functions bound to `extern fn` symbols (the
 * driver calls them through SuetHost, src/suet/suet-host.c, with values
 * marshalled by src/compiler/suet/marshal.tlw), a program loaded once and
 * called function by function (src/compiler/suet/plugin.tlw), the boxed
 * TallowSuetValue roots, and the ::output signal.
 */

#include "tallow-suet.h"
#include "tallow-suet-private.h"
#include "tlwsuet.h"
#include "suet-rt.h"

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
	/* an empty allowlist allows no GIR call (0.25.1) */
	gboolean         restrict_gir;
	/* the REPL session of tallow_suet_eval(), made on first use */
	SuetReplSession *session;
	SuetVmVm        *machine;
	/* host bindings: the table the driver calls through, the bound
	 * functions (symbol -> HostFunc) and the host modules */
	SuetHost        *host;
	GHashTable      *host_funcs;
	GPtrArray       *mod_names;
	GPtrArray       *mod_sources;
	/* the program loaded for calls, its machine, and its generation
	 * (values of an earlier one are refused) */
	SuetPlgPlugin   *plugin;
	SuetVmVm        *pmachine;
	guint64          generation;
	/* roots whose TallowSuetValue was released, dropped before the next call */
	GArray          *released;
	/* a program is running on this host (a host function calling back
	 * into it is refused); a setting changed meanwhile drops the REPL
	 * session once it is done */
	gboolean         busy;
	gboolean         session_stale;
};

/* one bound host function */
typedef struct
{
	TallowSuetHostFunc  func;
	gpointer            user_data;
	GDestroyNotify      destroy;
} HostFunc;

struct _TallowSuetValue
{
	gint         ref_count;
	TallowSuet  *owner;
	gint64       root;
	gint64       type_index;
	guint64      generation;
	gchar       *type_name;
};

G_DEFINE_FINAL_TYPE(TallowSuet, tallow_suet, G_TYPE_OBJECT)
G_DEFINE_QUARK(tallow-suet-error-quark, tallow_suet_error)
G_DEFINE_BOXED_TYPE(TallowSuetValue, tallow_suet_value, tallow_suet_value_ref, tallow_suet_value_unref)

enum
{
	SIGNAL_OUTPUT,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

enum
{
	PROP_0,
	PROP_STD_DIR,
	PROP_MAX_STEPS,
	PROP_MAX_MEMORY,
	PROP_MAX_DEPTH,
	PROP_SANDBOX,
	PROP_RESTRICT_GIR,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

static void host_error(TallowSuet *self, const gchar *msg, GError **error);

/* drop the REPL session (settings changed, or reset); while it runs,
 * once it is done */
static void
drop_session(
	TallowSuet *self
){
	if (self->busy) {
		self->session_stale = TRUE;
		return;
	}
	self->session_stale = FALSE;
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
	g_clear_pointer(&self->plugin, suet_plg_plugin_free);
	g_clear_pointer(&self->pmachine, suet_vm_vm_free);
	/* the driver's table points back here: cut it before it outlives us */
	suet_host_set_owner(self->host, NULL, NULL, NULL, NULL, NULL);
	suet_host_unref(self->host);
	g_hash_table_unref(self->host_funcs);
	g_ptr_array_unref(self->mod_names);
	g_ptr_array_unref(self->mod_sources);
	g_array_unref(self->released);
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
	case PROP_RESTRICT_GIR:
		g_value_set_boolean(value, self->restrict_gir);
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
	case PROP_RESTRICT_GIR:
		tallow_suet_set_restrict_gir(self, g_value_get_boolean(value));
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
	/**
	 * TallowSuet:restrict-gir:
	 *
	 * Allow only the GIR calls tallow_suet_allow_gir() lists: with an empty
	 * allowlist, none. When %FALSE (the default) an empty allowlist allows
	 * every namespace. Independent of #TallowSuet:sandbox, which is about
	 * capabilities.
	 *
	 * Since: 0.25.1
	 */
	props[PROP_RESTRICT_GIR] = g_param_spec_boolean("restrict-gir", NULL, NULL, FALSE,
		G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
	g_object_class_install_properties(object_class, N_PROPS, props);

	/**
	 * TallowSuet::output:
	 * @self: the #TallowSuet
	 * @text: what the program wrote, with print()'s newline
	 * @is_error: it went to stderr (printerr(), write_err())
	 *
	 * Emitted for print(), printerr(), write() and write_err() of every
	 * program this host runs (run, eval, call) while any handler is
	 * connected; the text then goes only to the handlers, not to the
	 * process's stdout and stderr. Since 0.23.
	 */
	signals[SIGNAL_OUTPUT] = g_signal_new("output", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_BOOLEAN);
}

/* ---- the host table's callbacks ---- */

/* SuetHostInvoke: call the host function bound to `symbol` */
static gboolean
host_invoke(
	gpointer        owner,
	const gchar    *symbol,
	const GValue   *args,
	guint           n_args,
	GValue         *result,
	GError        **error
){
	TallowSuet *self;
	HostFunc *hf;

	self = TALLOW_SUET(owner);
	hf = g_hash_table_lookup(self->host_funcs, symbol);
	if (hf == NULL) {
		g_set_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_CALL, "no host function is bound to %s", symbol);
		return FALSE;
	}
	return hf->func(self, args, n_args, result, hf->user_data, error);
}

/* SuetHostOutput: with no text, whether output is routed; else emit it */
static gboolean
host_output(
	gpointer        owner,
	const gchar    *text,
	gboolean        is_error
){
	TallowSuet *self;

	self = TALLOW_SUET(owner);
	if (text == NULL)
		return g_signal_has_handler_pending(self, signals[SIGNAL_OUTPUT], 0, FALSE);
	g_signal_emit(self, signals[SIGNAL_OUTPUT], 0, text, is_error);
	return TRUE;
}

/* a new TallowSuetValue for root `root` (type index `type_index`) of the
 * loaded program */
static TallowSuetValue *
value_new(
	TallowSuet     *self,
	gint64          root,
	gint64          type_index,
	const gchar    *type_name
){
	TallowSuetValue *v;

	v = g_new0(TallowSuetValue, 1);
	v->ref_count = 1;
	v->owner = g_object_ref(self);
	v->root = root;
	v->type_index = type_index;
	v->generation = self->generation;
	v->type_name = g_strdup(type_name);
	return v;
}

/* SuetHostWrap: a new TallowSuetValue for a root of the loaded program */
static void
host_wrap(
	gpointer        owner,
	gint64          root,
	gint64          type_index,
	const gchar    *type_name,
	GValue         *out
){
	TallowSuet *self;

	self = TALLOW_SUET(owner);
	g_value_init(out, TALLOW_TYPE_SUET_VALUE);
	g_value_take_boxed(out, value_new(self, root, type_index, type_name));
}

/* SuetHostUnwrap: the root of a TallowSuetValue (-2: not one; -1: not
 * usable here, `error` says why) */
static gint64
host_unwrap(
	gpointer        owner,
	const GValue   *value,
	gint64         *type_index,
	GError        **error
){
	TallowSuet *self;
	TallowSuetValue *v;

	self = TALLOW_SUET(owner);
	if (!G_VALUE_HOLDS(value, TALLOW_TYPE_SUET_VALUE))
		return -2;
	v = g_value_get_boxed(value);
	if (v == NULL) {
		g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS, "a NULL TallowSuetValue");
		return -1;
	}
	if (v->owner != self) {
		g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS,
			"the TallowSuetValue belongs to another TallowSuet");
		return -1;
	}
	if (v->generation != self->generation || self->plugin == NULL) {
		g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_NOT_LOADED,
			"the TallowSuetValue belongs to a program loaded before the current one");
		return -1;
	}
	if (type_index != NULL)
		*type_index = v->type_index;
	return v->root;
}

/* a bound host function's data released */
static void
host_func_free(
	gpointer    p
){
	HostFunc *hf;

	hf = (HostFunc *)p;
	if (hf->destroy != NULL)
		hf->destroy(hf->user_data);
	g_free(hf);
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
	self->host = suet_host_new();
	suet_host_set_owner(self->host, self, host_invoke, host_output, host_wrap, host_unwrap);
	self->host_funcs = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, host_func_free);
	self->mod_names = g_ptr_array_new_with_free_func(g_free);
	self->mod_sources = g_ptr_array_new_with_free_func(g_free);
	self->released = g_array_new(FALSE, FALSE, sizeof(gint64));
	self->generation = 1;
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
 * allowed (none with #TallowSuet:restrict-gir); once anything is listed,
 * GIR calls outside the list are refused.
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

/**
 * tallow_suet_get_restrict_gir:
 * @self: a #TallowSuet
 *
 * Returns: whether only the GIR calls on the allowlist are allowed (an
 *   empty list allowing none)
 *
 * Since: 0.25.1
 */
gboolean
tallow_suet_get_restrict_gir(
	TallowSuet *self
){
	g_return_val_if_fail(TALLOW_IS_SUET(self), FALSE);
	return self->restrict_gir;
}

/**
 * tallow_suet_set_restrict_gir:
 * @self: a #TallowSuet
 * @restrict_gir: allow only the GIR calls tallow_suet_allow_gir() lists
 *
 * With %TRUE and no tallow_suet_allow_gir() a program can call no GIR
 * function at all; each allowed pattern opens what it names. Takes effect
 * for the next run, call or REPL session.
 *
 * Since: 0.25.1
 */
void
tallow_suet_set_restrict_gir(
	TallowSuet *self,
	gboolean    restrict_gir
){
	g_return_if_fail(TALLOW_IS_SUET(self));
	restrict_gir = restrict_gir != FALSE;
	if (self->restrict_gir == restrict_gir)
		return;
	self->restrict_gir = restrict_gir;
	drop_session(self);
	g_object_notify_by_pspec(G_OBJECT(self), props[PROP_RESTRICT_GIR]);
}

/* a run's outcome as the return value and error of the public API */
static gboolean
take_result(
	TallowSuet         *self,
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
	} else if (g_strcmp0(r->how, "host") == 0) {
		host_error(self, r->msg, error);
	} else {
		g_set_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_CALL, "%s", r->msg);
	}
	tlwsuet_run_result_free(r);
	return ok;
}

/* the error of a host function that ended a run: its own, as it was */
static void
host_error(
	TallowSuet     *self,
	const gchar    *msg,
	GError        **error
){
	GError *e;

	e = suet_host_steal_error(self->host);
	if (e != NULL)
		g_propagate_error(error, e);
	else
		g_set_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_CALL, "%s", msg);
}

/* refuse to start while a program runs on this host */
static gboolean
check_idle(
	TallowSuet     *self,
	GError        **error
){
	if (!self->busy)
		return TRUE;
	g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_BUSY,
		"the TallowSuet is running a program (a host function cannot call back into it)");
	return FALSE;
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

	if (!check_idle(self, error))
		return FALSE;
	args = args_array(path, argv);
	self->busy = TRUE;
	r = tlwsuet_run(path, source != NULL ? source : "", source != NULL, self->std_dir, self->includes, args,
		self->max_steps, self->max_memory, self->max_depth, self->gir_allow, self->restrict_gir, self->sandbox,
		self->caps, !self->sandbox, self->mod_names, self->mod_sources, self->host);
	self->busy = FALSE;
	return take_result(self, r, exit_status, error);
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
	r = tlwsuet_disassemble(path, source != NULL ? source : "", source != NULL, self->std_dir, self->includes,
		self->mod_names, self->mod_sources, self->host);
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
	gboolean ok;

	g_return_val_if_fail(TALLOW_IS_SUET(self), FALSE);
	g_return_val_if_fail(input != NULL, FALSE);
	if (!check_idle(self, error))
		return FALSE;
	if (self->session == NULL) {
		self->session = tlwsuet_session_new(self->std_dir, self->includes, self->max_steps, self->max_memory,
			self->max_depth, self->gir_allow, self->restrict_gir, self->sandbox, self->caps, !self->sandbox, self->mod_names,
			self->mod_sources, self->host);
		self->session->quiet = TRUE;
		self->machine = tlwsuet_machine_new();
	}
	self->busy = TRUE;
	self->machine = tlwsuet_session_eval(self->session, g_steal_pointer(&self->machine), input);
	self->busy = FALSE;
	ok = self->session->ok;
	if (!ok)
		g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_FAILED, self->session->error_);
	if (self->session_stale)
		drop_session(self);
	return ok;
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
	if (self->busy)
		return;
	drop_session(self);
}

/* ---- host bindings ---- */

/**
 * tallow_suet_add_module_source:
 * @self: a #TallowSuet
 * @module_name: the module's dotted name, as the program imports it ("szzl", "szzl.ui")
 * @source: its Tallow source
 *
 * Registers a host module: Tallow source every program this host checks
 * can `import`, typically the `extern fn` declarations of the host's
 * functions (bound with tallow_suet_add_host_function()) and types and
 * helpers written in Tallow. It is found before any file of the same
 * name and is reported as `<host>/NAME.tlw` in diagnostics; its `extern
 * fn`s need no `ffi` capability. Registering a name again replaces the
 * source. Takes effect for the next load, run or REPL session.
 *
 * Since: 0.23
 */
void
tallow_suet_add_module_source(
	TallowSuet     *self,
	const gchar    *module_name,
	const gchar    *source
){
	guint i;

	g_return_if_fail(TALLOW_IS_SUET(self));
	g_return_if_fail(module_name != NULL);
	g_return_if_fail(source != NULL);
	for (i = 0; i < self->mod_names->len; i++) {
		if (g_strcmp0(g_ptr_array_index(self->mod_names, i), module_name) == 0) {
			g_free(g_ptr_array_index(self->mod_sources, i));
			g_ptr_array_index(self->mod_sources, i) = g_strdup(source);
			drop_session(self);
			return;
		}
	}
	g_ptr_array_add(self->mod_names, g_strdup(module_name));
	g_ptr_array_add(self->mod_sources, g_strdup(source));
	drop_session(self);
}

/**
 * tallow_suet_add_host_function:
 * @self: a #TallowSuet
 * @symbol: the C symbol of an `extern fn` (`extern fn now() -> i64 = "szzl_now";`)
 * @func: (scope notified) (closure user_data) (destroy destroy): the host
 *   function called instead of a C function
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data when the binding is replaced or
 *   @self finalized
 *
 * Binds @symbol to @func: every program this host runs calls @func for
 * an `extern fn` with that symbol, with the arguments marshalled by their
 * Tallow types (docs/reference/libtallow-suet.org has the table), and
 * marshals the result it sets back by the extern's result type. A bound
 * symbol is the host's grant: the sandbox lets the call through like the
 * standard library's functions (it needs no `ffi`). Binding a symbol again
 * replaces the function. Takes effect for the next load, run or REPL
 * session.
 *
 * Since: 0.23
 */
void
tallow_suet_add_host_function(
	TallowSuet         *self,
	const gchar        *symbol,
	TallowSuetHostFunc  func,
	gpointer            user_data,
	GDestroyNotify      destroy
){
	HostFunc *hf;

	g_return_if_fail(TALLOW_IS_SUET(self));
	g_return_if_fail(symbol != NULL);
	g_return_if_fail(func != NULL);
	hf = g_new0(HostFunc, 1);
	hf->func = func;
	hf->user_data = user_data;
	hf->destroy = destroy;
	g_hash_table_replace(self->host_funcs, g_strdup(symbol), hf);
	suet_host_bind(self->host, symbol);
	drop_session(self);
}

/* drop the roots whose TallowSuetValue was released (machine idle) */
static void
flush_released(
	TallowSuet *self
){
	if (self->released->len == 0 || self->busy || self->pmachine == NULL)
		return;
	self->pmachine = suet_plg_plugin_release(g_steal_pointer(&self->pmachine), self->released);
	g_array_set_size(self->released, 0);
}

/**
 * tallow_suet_unload:
 * @self: a #TallowSuet
 *
 * Forgets the program loaded with tallow_suet_load_file() and its heap.
 * #TallowSuetValue<!-- -->s of it can no longer be used. Does nothing
 * while a program runs.
 *
 * Since: 0.23
 */
void
tallow_suet_unload(
	TallowSuet *self
){
	g_return_if_fail(TALLOW_IS_SUET(self));
	if (self->busy)
		return;
	g_clear_pointer(&self->plugin, suet_plg_plugin_free);
	g_clear_pointer(&self->pmachine, suet_vm_vm_free);
	g_array_set_size(self->released, 0);
	self->generation++;
}

static gboolean
load(
	TallowSuet     *self,
	const gchar    *path,
	const gchar    *source,
	GError        **error
){
	SuetPlgLoaded *r;
	gboolean ok;

	if (!check_idle(self, error))
		return FALSE;
	tallow_suet_unload(self);
	self->busy = TRUE;
	r = suet_plg_plugin_load(path, source != NULL ? source : "", source != NULL, self->std_dir, self->includes,
		self->mod_names, self->mod_sources, self->host);
	ok = g_strcmp0(r->how, "ok") == 0 && r->plugin != NULL;
	if (ok) {
		self->plugin = g_steal_pointer(&r->plugin);
		self->pmachine = suet_plg_plugin_machine(self->plugin);
	} else if (g_strcmp0(r->how, "unsupported") == 0) {
		g_set_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_UNSUPPORTED, "%s:\n%s", r->msg, r->report);
	} else {
		g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_COMPILE,
			r->report[0] != '\0' ? r->report : r->msg);
	}
	self->busy = FALSE;
	suet_plg_loaded_free(r);
	if (self->session_stale)
		drop_session(self);
	return ok;
}

/**
 * tallow_suet_load_file:
 * @self: a #TallowSuet
 * @path: a Tallow program (a plugin)
 * @error: return location for a #TallowSuetError
 *
 * Checks and compiles the program and keeps it, with a heap, for
 * tallow_suet_call(). Every non-generic function of its root module can
 * then be called by name; `main` need not exist and is not run. A Tallow
 * module has no initialisation code (a module-level `let` is a constant),
 * so loading runs nothing: a plugin that needs setting up exports a
 * function (say `init`) the host calls first. Loading replaces the
 * program loaded before (its values can no longer be used); when it fails
 * no program is loaded.
 *
 * Returns: %TRUE when the program loaded
 *
 * Since: 0.23
 */
gboolean
tallow_suet_load_file(
	TallowSuet     *self,
	const gchar    *path,
	GError        **error
){
	g_return_val_if_fail(TALLOW_IS_SUET(self), FALSE);
	g_return_val_if_fail(path != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);
	return load(self, path, NULL, error);
}

/**
 * tallow_suet_load_source:
 * @self: a #TallowSuet
 * @name: a file name for the program (diagnostics, relative imports)
 * @source: the program's text
 * @error: return location for a #TallowSuetError
 *
 * Like tallow_suet_load_file() for text that never had a file.
 *
 * Returns: %TRUE when the program loaded
 *
 * Since: 0.23
 */
gboolean
tallow_suet_load_source(
	TallowSuet     *self,
	const gchar    *name,
	const gchar    *source,
	GError        **error
){
	g_return_val_if_fail(TALLOW_IS_SUET(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);
	g_return_val_if_fail(source != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);
	return load(self, name, source, error);
}

/**
 * tallow_suet_is_loaded:
 * @self: a #TallowSuet
 *
 * Returns: whether a program is loaded for tallow_suet_call()
 *
 * Since: 0.23
 */
gboolean
tallow_suet_is_loaded(
	TallowSuet *self
){
	g_return_val_if_fail(TALLOW_IS_SUET(self), FALSE);
	return self->plugin != NULL;
}

/**
 * tallow_suet_has_function:
 * @self: a #TallowSuet
 * @name: a function name
 *
 * Returns: whether the loaded program has a function @name the host can
 *   call (%FALSE when none is loaded)
 *
 * Since: 0.23
 */
gboolean
tallow_suet_has_function(
	TallowSuet     *self,
	const gchar    *name
){
	g_return_val_if_fail(TALLOW_IS_SUET(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);
	return self->plugin != NULL && suet_plg_plugin_has(self->plugin, name);
}

/**
 * tallow_suet_list_functions:
 * @self: a #TallowSuet
 *
 * Returns: (transfer full) (array zero-terminated=1): the functions of
 *   the loaded program the host can call, sorted (empty when none is loaded)
 *
 * Since: 0.23
 */
gchar **
tallow_suet_list_functions(
	TallowSuet *self
){
	g_autoptr(GPtrArray) names = NULL;
	GStrvBuilder *b;
	gchar **out;
	guint i;

	g_return_val_if_fail(TALLOW_IS_SUET(self), NULL);
	b = g_strv_builder_new();
	if (self->plugin != NULL) {
		names = suet_plg_plugin_names(self->plugin);
		for (i = 0; i < names->len; i++)
			g_strv_builder_add(b, g_ptr_array_index(names, i));
	}
	out = g_strv_builder_end(b);
	g_strv_builder_unref(b);
	return out;
}

/* a [str] of the generated code as a new strv (the array is released) */
static gchar **
strv_take(
	GPtrArray  *xs
){
	GStrvBuilder *b;
	gchar **out;
	guint i;

	b = g_strv_builder_new();
	for (i = 0; i < xs->len; i++)
		g_strv_builder_add(b, g_ptr_array_index(xs, i));
	out = g_strv_builder_end(b);
	g_strv_builder_unref(b);
	g_ptr_array_unref(xs);
	return out;
}

/**
 * tallow_suet_get_function_signature:
 * @self: a #TallowSuet
 * @name: a function of the loaded program
 * @param_names: (out) (optional) (array zero-terminated=1) (transfer full):
 *   its parameter names, in order
 * @param_types: (out) (optional) (array zero-terminated=1) (transfer full):
 *   their Tallow types ("i64", "State", "[str]", "?str", "(State, str)")
 * @result_type: (out) (optional) (transfer full): the Tallow type of its
 *   result ("()" when it returns nothing; for a `! GError` function the
 *   type of its success value)
 * @fallible: (out) (optional): whether it is `! GError`
 * @error: return location for a #TallowSuetError
 *
 * The signature of a function tallow_suet_call() can call, so a host can
 * check a plugin's entry points when it loads it rather than at the first
 * call. The type names are those of tallow_suet_value_get_type_name() and
 * of the marshalling table. Fails with %TALLOW_SUET_ERROR_NOT_LOADED when
 * no program is loaded and %TALLOW_SUET_ERROR_NOT_FOUND when it has no
 * such function.
 *
 * Returns: %TRUE when the function exists (the out arguments set)
 *
 * Since: 0.25.1
 */
gboolean
tallow_suet_get_function_signature(
	TallowSuet     *self,
	const gchar    *name,
	gchar        ***param_names,
	gchar        ***param_types,
	gchar         **result_type,
	gboolean       *fallible,
	GError        **error
){
	g_return_val_if_fail(TALLOW_IS_SUET(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);
	if (self->plugin == NULL) {
		g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_NOT_LOADED,
			"no program is loaded (tallow_suet_load_file)");
		return FALSE;
	}
	if (!suet_plg_plugin_has(self->plugin, name)) {
		g_set_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_NOT_FOUND, "the program has no function `%s`", name);
		return FALSE;
	}
	if (param_names != NULL)
		*param_names = strv_take(suet_plg_plugin_param_names(self->plugin, name));
	if (param_types != NULL)
		*param_types = strv_take(suet_plg_plugin_param_types(self->plugin, name));
	if (result_type != NULL)
		*result_type = suet_plg_plugin_result_type(self->plugin, name);
	if (fallible != NULL)
		*fallible = suet_plg_plugin_fallible(self->plugin, name);
	return TRUE;
}

/* the call's outcome (pl->how, pl->msg) as a GError */
static void
call_error(
	TallowSuet     *self,
	GError        **error
){
	SuetPlgPlugin *pl;
	const gchar *how;

	pl = self->plugin;
	how = pl->how;
	if (g_strcmp0(how, "notfound") == 0)
		g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_NOT_FOUND, pl->msg);
	else if (g_strcmp0(how, "args") == 0)
		g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS, pl->msg);
	else if (g_strcmp0(how, "panic") == 0)
		g_set_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_PANIC, "panic: %s", pl->msg);
	else if (g_strcmp0(how, "limit") == 0)
		g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_LIMIT, pl->msg);
	else if (g_strcmp0(how, "denied") == 0)
		g_set_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_DENIED, "sandbox: denied %s", pl->msg);
	else if (g_strcmp0(how, "host") == 0)
		host_error(self, pl->msg, error);
	else if (g_strcmp0(how, "failed") == 0 && pl->domain != 0)
		/* an error value the program got from a host function or a GIR
		 * call keeps its domain and code */
		g_set_error_literal(error, (GQuark)pl->domain, (gint)pl->code, pl->msg);
	else if (g_strcmp0(how, "failed") == 0 || g_strcmp0(how, "exit") == 0)
		g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_FAILED, pl->msg);
	else
		g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_CALL, pl->msg);
}

/**
 * tallow_suet_call:
 * @self: a #TallowSuet
 * @name: a function of the loaded program
 * @args: (array length=n_args) (nullable): its arguments
 * @n_args: how many
 * @result: (out caller-allocates) (optional): receives the result
 * @error: return location for a #TallowSuetError
 *
 * Calls one function of the program loaded with tallow_suet_load_file().
 * The arguments are marshalled by the function's parameter types: a plain
 * #GValue for scalars, strings and `[str]`, a #GVariant of the type's
 * GVariant form, or a #TallowSuetValue of the same type
 * (docs/reference/libtallow-suet.org has the table). The result's
 * representation follows @result: unset (%G_VALUE_INIT) gets the plain
 * #GValue for scalars, strings and `[str]` and a #TallowSuetValue for
 * anything else; initialised to %G_TYPE_VARIANT it gets the GVariant form;
 * to %TALLOW_TYPE_SUET_VALUE, a #TallowSuetValue; to another type, the plain
 * value transformed to it. A `()` or `none` result leaves @result unset.
 *
 * Each call runs under the current limits (#TallowSuet:max-steps counts
 * from zero for every call, #TallowSuet:max-memory measures the whole
 * heap) and sandbox. A call that fails (a panic, a limit, a denied
 * request, an error value of a `! GError` function: %TALLOW_SUET_ERROR_FAILED,
 * or the original domain and code when the error came from a host
 * function or a GIR call) leaves the heap and every #TallowSuetValue as
 * they were. Calling back from a host function fails with
 * %TALLOW_SUET_ERROR_BUSY.
 *
 * Returns: %TRUE when the function returned
 *
 * Since: 0.23
 */
gboolean
tallow_suet_call(
	TallowSuet     *self,
	const gchar    *name,
	const GValue   *args,
	guint           n_args,
	GValue         *result,
	GError        **error
){
	SuetDrvPolicy *pol;
	GValue out = G_VALUE_INIT;
	const gchar *want;
	guint i;

	g_return_val_if_fail(TALLOW_IS_SUET(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);
	g_return_val_if_fail(args != NULL || n_args == 0, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);
	if (!check_idle(self, error))
		return FALSE;
	if (self->plugin == NULL) {
		g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_NOT_LOADED,
			"no program is loaded (tallow_suet_load_file)");
		return FALSE;
	}
	flush_released(self);

	/* the arguments and how the result is wanted */
	suet_host_clear(self->host);
	for (i = 0; i < n_args; i++)
		suet_host_stage(self->host, &args[i]);
	want = "natural";
	if (result != NULL && G_IS_VALUE(result)) {
		if (G_VALUE_HOLDS_VARIANT(result))
			want = "variant";
		else if (G_VALUE_HOLDS(result, TALLOW_TYPE_SUET_VALUE))
			want = "value";
	}
	suet_host_set_want(self->host, want);

	/* the call, under the settings of now */
	pol = tlwsuet_make_policy(self->max_steps, self->max_memory, self->max_depth, self->gir_allow, self->restrict_gir,
		self->sandbox, self->caps, !self->sandbox);
	self->busy = TRUE;
	self->pmachine = suet_plg_plugin_call(self->plugin, g_steal_pointer(&self->pmachine), name, pol);
	self->busy = FALSE;
	if (self->session_stale)
		drop_session(self);
	flush_released(self);
	if (g_strcmp0(self->plugin->how, "ok") != 0) {
		suet_host_clear(self->host);
		call_error(self, error);
		return FALSE;
	}

	/* the result, as the caller asked */
	suet_host_take_result(self->host, &out);
	if (result == NULL) {
		if (G_IS_VALUE(&out))
			g_value_unset(&out);
		return TRUE;
	}
	if (!G_IS_VALUE(result)) {
		*result = out;
		return TRUE;
	}
	if (!G_IS_VALUE(&out)) {
		g_value_unset(result);
		return TRUE;
	}
	if (G_VALUE_TYPE(&out) == G_VALUE_TYPE(result)) {
		g_value_unset(result);
		*result = out;
		return TRUE;
	}
	if (g_value_type_transformable(G_VALUE_TYPE(&out), G_VALUE_TYPE(result)) && g_value_transform(&out, result)) {
		g_value_unset(&out);
		return TRUE;
	}
	g_set_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS, "the result of `%s` is a %s, not a %s", name,
		G_VALUE_TYPE_NAME(&out), G_VALUE_TYPE_NAME(result));
	g_value_unset(&out);
	return FALSE;
}

/* ---- TallowSuetValue ---- */

/**
 * tallow_suet_value_ref:
 * @value: a #TallowSuetValue
 *
 * Returns: (transfer full): @value
 *
 * Since: 0.23
 */
TallowSuetValue *
tallow_suet_value_ref(
	TallowSuetValue    *value
){
	g_return_val_if_fail(value != NULL, NULL);
	g_atomic_int_inc(&value->ref_count);
	return value;
}

/**
 * tallow_suet_value_unref:
 * @value: (transfer full): a #TallowSuetValue
 *
 * Drops a reference. With the last one the VM value is no longer a root
 * and the collector may free it.
 *
 * Since: 0.23
 */
void
tallow_suet_value_unref(
	TallowSuetValue    *value
){
	TallowSuet *owner;

	g_return_if_fail(value != NULL);
	if (!g_atomic_int_dec_and_test(&value->ref_count))
		return;
	owner = value->owner;
	if (value->generation == owner->generation) {
		g_array_append_val(owner->released, value->root);
		flush_released(owner);
	}
	g_free(value->type_name);
	g_free(value);
	g_object_unref(owner);
}

/**
 * tallow_suet_value_get_suet:
 * @value: a #TallowSuetValue
 *
 * Returns: (transfer none): the #TallowSuet it belongs to
 *
 * Since: 0.23
 */
TallowSuet *
tallow_suet_value_get_suet(
	TallowSuetValue    *value
){
	g_return_val_if_fail(value != NULL, NULL);
	return value->owner;
}

/**
 * tallow_suet_value_get_type_name:
 * @value: a #TallowSuetValue
 *
 * Returns: (transfer none): its Tallow type ("State", "[i64]", "?str")
 *
 * Since: 0.23
 */
const gchar *
tallow_suet_value_get_type_name(
	TallowSuetValue    *value
){
	g_return_val_if_fail(value != NULL, NULL);
	return value->type_name;
}

/**
 * tallow_suet_value_to_variant:
 * @value: a #TallowSuetValue
 * @error: return location for a #TallowSuetError
 *
 * The value's GVariant form (docs/reference/libtallow-suet.org). Fails
 * for a type that has none (a function, a handle), for a value of a
 * program loaded before the current one, and while its #TallowSuet runs
 * a program (%TALLOW_SUET_ERROR_BUSY).
 *
 * Returns: (transfer full) (nullable): a new #GVariant (not floating)
 *
 * Since: 0.23
 */
GVariant *
tallow_suet_value_to_variant(
	TallowSuetValue    *value,
	GError            **error
){
	TallowSuet *self;
	g_autofree gchar *why = NULL;
	GVariant *v;

	g_return_val_if_fail(value != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);
	self = value->owner;
	if (!check_idle(self, error))
		return NULL;
	if (self->plugin == NULL || value->generation != self->generation) {
		g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_NOT_LOADED,
			"the TallowSuetValue belongs to a program loaded before the current one");
		return NULL;
	}
	why = suet_plg_plugin_variant(self->plugin, self->pmachine, value->root, value->type_index);
	if (why[0] != '\0') {
		g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS, why);
		return NULL;
	}
	v = suet_gvb_take(self->host);
	if (v == NULL)
		g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS, "the value has no GVariant form");
	return v;
}

/* the value can be read now: its host idle, its program the current one */
static gboolean
value_usable(
	TallowSuetValue    *value,
	GError            **error
){
	TallowSuet *self;

	self = value->owner;
	if (!check_idle(self, error))
		return FALSE;
	if (self->plugin == NULL || value->generation != self->generation) {
		g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_NOT_LOADED,
			"the TallowSuetValue belongs to a program loaded before the current one");
		return FALSE;
	}
	flush_released(self);
	return TRUE;
}

/**
 * tallow_suet_value_get_child:
 * @value: a #TallowSuetValue
 * @key: which part: an element of a tuple or an array by index ("0",
 *   "1", ...), a field of a struct by name (or position), a field of a
 *   sum's payload by name (or position), an entry of a map by key
 * @error: return location for a #TallowSuetError
 *
 * A part of the value as a #TallowSuetValue of its own (a new root), so a
 * host can split a `(State, str)` result, or read one field of a state,
 * without converting the whole value to a #GVariant. The part is not a
 * copy: it is the same VM value the parent holds, as in Tallow. Fails
 * with %TALLOW_SUET_ERROR_ARGS when the value has no such part (an index
 * out of range, an unknown field, a scalar, `none`), and as
 * tallow_suet_value_to_variant() does for a value of an earlier program
 * or a busy #TallowSuet.
 *
 * Returns: (transfer full) (nullable): the part
 *
 * Since: 0.25.1
 */
TallowSuetValue *
tallow_suet_value_get_child(
	TallowSuetValue    *value,
	const gchar        *key,
	GError            **error
){
	TallowSuet *self;
	g_autofree gchar *name = NULL;

	g_return_val_if_fail(value != NULL, NULL);
	g_return_val_if_fail(key != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);
	if (!value_usable(value, error))
		return NULL;
	self = value->owner;
	self->pmachine = suet_plg_plugin_child(self->plugin, g_steal_pointer(&self->pmachine), value->root,
		value->type_index, key);
	if (g_strcmp0(self->plugin->how, "ok") != 0) {
		g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS, self->plugin->msg);
		return NULL;
	}
	name = suet_plg_plugin_type_name(self->plugin, self->plugin->code);
	return value_new(self, self->pmachine->r, self->plugin->code, name);
}

/**
 * tallow_suet_value_get_length:
 * @value: a #TallowSuetValue
 * @error: return location for a #TallowSuetError
 *
 * How many parts tallow_suet_value_get_child() can reach: the elements
 * of a tuple or an array, the fields of a struct or of a sum's payload,
 * the entries of a map.
 *
 * Returns: the number of parts, or -1 (with @error set: %TALLOW_SUET_ERROR_ARGS)
 *   when the value has none (a scalar, a string, `none`)
 *
 * Since: 0.25.1
 */
gint64
tallow_suet_value_get_length(
	TallowSuetValue    *value,
	GError            **error
){
	TallowSuet *self;

	g_return_val_if_fail(value != NULL, -1);
	g_return_val_if_fail(error == NULL || *error == NULL, -1);
	if (!value_usable(value, error))
		return -1;
	self = value->owner;
	self->pmachine = suet_plg_plugin_length(g_steal_pointer(&self->pmachine), self->plugin->p, value->root,
		value->type_index);
	if (self->pmachine->r < 0) {
		g_set_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS, "a value of type %s has no parts",
			value->type_name);
		return -1;
	}
	return self->pmachine->r;
}

/**
 * tallow_suet_value_dup_variant_name:
 * @value: a #TallowSuetValue
 * @error: return location for a #TallowSuetError
 *
 * The variant a value of a sum type (`type Shape = | Circle { r: f64 } |
 * ...`) or a Tallow enum holds, by name ("Circle"): with it a host picks
 * the payload fields tallow_suet_value_get_child() can read.
 *
 * Returns: (transfer full) (nullable): the variant's name, or %NULL (with
 *   @error set: %TALLOW_SUET_ERROR_ARGS) for a value of another type
 *
 * Since: 0.25.1
 */
gchar *
tallow_suet_value_dup_variant_name(
	TallowSuetValue    *value,
	GError            **error
){
	TallowSuet *self;
	gchar *name;

	g_return_val_if_fail(value != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);
	if (!value_usable(value, error))
		return NULL;
	self = value->owner;
	name = suet_plg_plugin_variant_name(self->pmachine, self->plugin->p, value->root, value->type_index);
	if (name[0] == '\0') {
		g_free(name);
		g_set_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS, "a value of type %s has no variant",
			value->type_name);
		return NULL;
	}
	return name;
}

/**
 * tallow_suet_value_new_from_variant:
 * @self: a #TallowSuet with a program loaded
 * @type_name: a Tallow type the program passes ("State", "[str]",
 *   "(State, str)"), spelled as tallow_suet_value_get_type_name() and
 *   tallow_suet_get_function_signature() spell it
 * @variant: a #GVariant of the type's GVariant form (a floating
 *   reference is sunk)
 * @error: return location for a #TallowSuetError
 *
 * Makes a VM value from @variant without calling the program, as a
 * #TallowSuetValue: a saved state restored, say. The type must be one the
 * loaded program's callable functions or host functions pass (a type no
 * signature mentions is %TALLOW_SUET_ERROR_NOT_FOUND); @variant is
 * checked like a call argument (%TALLOW_SUET_ERROR_ARGS when it does not
 * fit).
 *
 * Returns: (transfer full) (nullable): the new value
 *
 * Since: 0.25.1
 */
TallowSuetValue *
tallow_suet_value_new_from_variant(
	TallowSuet     *self,
	const gchar    *type_name,
	GVariant       *variant,
	GError        **error
){
	g_autoptr(GVariant) v = NULL;
	g_autofree gchar *name = NULL;

	g_return_val_if_fail(TALLOW_IS_SUET(self), NULL);
	g_return_val_if_fail(type_name != NULL, NULL);
	g_return_val_if_fail(variant != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);
	v = g_variant_ref_sink(variant);
	if (!check_idle(self, error))
		return NULL;
	if (self->plugin == NULL) {
		g_set_error_literal(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_NOT_LOADED,
			"no program is loaded (tallow_suet_load_file)");
		return NULL;
	}
	flush_released(self);
	self->pmachine = suet_plg_plugin_from_variant(self->plugin, g_steal_pointer(&self->pmachine), type_name, v);
	if (g_strcmp0(self->plugin->how, "ok") != 0) {
		g_set_error_literal(error, TALLOW_SUET_ERROR,
			g_strcmp0(self->plugin->how, "notfound") == 0 ? TALLOW_SUET_ERROR_NOT_FOUND : TALLOW_SUET_ERROR_ARGS,
			self->plugin->msg);
		return NULL;
	}
	name = suet_plg_plugin_type_name(self->plugin, self->plugin->code);
	return value_new(self, self->pmachine->r, self->plugin->code, name);
}

/* ---- for tests (not exported) ---- */

gint64
_tallow_suet_heap_live(
	TallowSuet *self,
	gboolean    collect
){
	if (self->pmachine == NULL)
		return -1;
	flush_released(self);
	self->pmachine = suet_plg_heap_live(g_steal_pointer(&self->pmachine), collect);
	return self->pmachine->r;
}
