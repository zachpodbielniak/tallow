/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tallow-module.c - TallowModule: a loaded Tallow program.
 *
 * A GObject over GModule. The shared object is opened with
 * G_MODULE_BIND_LOCAL so every program keeps its own symbols (two programs
 * both define `main` and the same helper names) and closed when the last
 * reference goes.
 *
 * Hot reload (0.21): a module built reloadable (--reloadable) calls its
 * functions through a table and exports tlw_reload_info(). A reload builds
 * the program again into a new shared object (a new *generation*), checks
 * that every GType it defines is compatible with the registered one, and
 * queues the swap as an idle callback on the module's main context. The
 * swap repoints every table slot of every earlier generation to the new
 * implementation of the same name and signature. Earlier generations stay
 * loaded (frames, closures and class methods may still point into them)
 * until the module is finalized.
 *
 *   reload() -> tallow_compiler_build() -> g_module_open -> layouts ok?
 *            -> pending generation + idle -> swap -> ::reloaded
 *   (any failure: ::reload-failed, the running code is kept)
 */

#define TALLOW_COMPILATION
#include "tallow-compiler.h"
#include "tallow-private.h"

#include <gio/gio.h>
#include <gmodule.h>
#include <string.h>
#include <tallow-rt.h>

/* how long a watch waits for a burst of file events to settle */
#define TALLOW_WATCH_DEBOUNCE_MS (150)

/* one build of the program, loaded */
typedef struct
{
	GModule                *module;
	gchar                  *path;
	gboolean                from_cache;
	/* NULL unless the build is reloadable */
	const TlwReloadInfo    *info;
} Generation;

struct _TallowModule
{
	GObject         parent_instance;
	/* Generation *, oldest first; the last one is current */
	GPtrArray      *gens;
	gboolean        reloadable;
	guint           generation;
	/* what a reload rebuilds */
	TallowCompiler *compiler;
	gchar          *source_path;
	gchar          *source_text;
	GPtrArray      *sources;
	/* where swaps and watch events run */
	GMainContext   *context;
	Generation     *pending;
	GPtrArray      *pending_sources;
	GSource        *swap_source;
	/* tallow_module_watch() */
	gboolean        watching;
	GPtrArray      *monitors;
	GSource        *debounce;
};

G_DEFINE_FINAL_TYPE(TallowModule, tallow_module, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_PATH,
	PROP_FROM_CACHE,
	PROP_RELOADABLE,
	PROP_GENERATION,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

enum
{
	SIG_RELOADED,
	SIG_RELOAD_FAILED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* the generated program's entry point */
typedef int (*TallowMainFunc)(int argc, char **argv);

static void
generation_free(
	gpointer    data
){
	Generation *g;

	g = data;
	if (g == NULL)
		return;
	if (g->module != NULL)
		g_module_close(g->module);
	g_free(g->path);
	g_free(g);
}

static Generation *
current(
	TallowModule   *self
){
	return (Generation *)g_ptr_array_index(self->gens, self->gens->len - 1);
}

/*
 * Opens @so_path as a generation; for a reloadable build also finds its
 * tlw_reload_info() and checks the ABI. NULL with
 * TALLOW_COMPILER_ERROR_LOAD on failure.
 */
static Generation *
generation_open(
	const gchar    *so_path,
	gboolean        from_cache,
	gboolean        reloadable,
	GError        **error
){
	Generation *g;
	gpointer sym;

	g = g_new0(Generation, 1);
	g->path = g_strdup(so_path);
	g->from_cache = from_cache;
	g->module = g_module_open(so_path, (GModuleFlags)(G_MODULE_BIND_LAZY | G_MODULE_BIND_LOCAL));
	if (g->module == NULL) {
		g_set_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_LOAD,
			"cannot load %s: %s", so_path, g_module_error());
		generation_free(g);
		return NULL;
	}
	if (!reloadable)
		return g;
	sym = NULL;
	if (!g_module_symbol(g->module, "tlw_reload_info", &sym) || sym == NULL) {
		g_set_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_LOAD,
			"%s is not a reloadable build (no tlw_reload_info)", so_path);
		generation_free(g);
		return NULL;
	}
	g->info = ((TlwReloadInfoFunc)(void (*)(void))sym)();
	if (g->info == NULL || g->info->abi != TLW_RELOAD_ABI) {
		g_set_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_LOAD,
			"%s was rendered for another reload ABI (%u, this libtallow has %d)",
			so_path, g->info != NULL ? g->info->abi : 0, TLW_RELOAD_ABI);
		generation_free(g);
		return NULL;
	}
	return g;
}

/* ---- GObject ---- */

static void
clear_monitors(
	TallowModule   *self
){
	if (self->debounce != NULL) {
		g_source_destroy(self->debounce);
		g_clear_pointer(&self->debounce, g_source_unref);
	}
	g_ptr_array_set_size(self->monitors, 0);
}

static void
tallow_module_dispose(
	GObject    *object
){
	TallowModule *self;

	self = TALLOW_MODULE(object);
	self->watching = FALSE;
	clear_monitors(self);
	G_OBJECT_CLASS(tallow_module_parent_class)->dispose(object);
}

static void
tallow_module_finalize(
	GObject    *object
){
	TallowModule *self;

	self = TALLOW_MODULE(object);
	/* the swap source holds a reference, so none is pending here */
	generation_free(self->pending);
	g_clear_pointer(&self->pending_sources, g_ptr_array_unref);
	g_ptr_array_unref(self->gens);
	g_clear_object(&self->compiler);
	g_free(self->source_path);
	g_free(self->source_text);
	g_clear_pointer(&self->sources, g_ptr_array_unref);
	g_ptr_array_unref(self->monitors);
	g_clear_pointer(&self->context, g_main_context_unref);
	G_OBJECT_CLASS(tallow_module_parent_class)->finalize(object);
}

static void
tallow_module_get_property(
	GObject        *object,
	guint           prop_id,
	GValue         *value,
	GParamSpec     *pspec
){
	TallowModule *self;

	self = TALLOW_MODULE(object);
	switch (prop_id) {
	case PROP_PATH:
		g_value_set_string(value, tallow_module_get_path(self));
		break;
	case PROP_FROM_CACHE:
		g_value_set_boolean(value, tallow_module_get_from_cache(self));
		break;
	case PROP_RELOADABLE:
		g_value_set_boolean(value, self->reloadable);
		break;
	case PROP_GENERATION:
		g_value_set_uint(value, self->generation);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		break;
	}
}

static void
tallow_module_class_init(
	TallowModuleClass  *klass
){
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = tallow_module_dispose;
	object_class->finalize = tallow_module_finalize;
	object_class->get_property = tallow_module_get_property;

	/**
	 * TallowModule:path:
	 *
	 * The current build's shared object.
	 */
	props[PROP_PATH] = g_param_spec_string("path", NULL, NULL, NULL,
		(GParamFlags)(G_PARAM_READABLE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS));

	/**
	 * TallowModule:from-cache:
	 *
	 * Whether the current build's shared object came from the cache.
	 */
	props[PROP_FROM_CACHE] = g_param_spec_boolean("from-cache", NULL, NULL, FALSE,
		(GParamFlags)(G_PARAM_READABLE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS));

	/**
	 * TallowModule:reloadable:
	 *
	 * Whether the module was built reloadable (since 0.21).
	 */
	props[PROP_RELOADABLE] = g_param_spec_boolean("reloadable", NULL, NULL, FALSE,
		(GParamFlags)(G_PARAM_READABLE | G_PARAM_STATIC_STRINGS));

	/**
	 * TallowModule:generation:
	 *
	 * How many reloads have been applied (since 0.21).
	 */
	props[PROP_GENERATION] = g_param_spec_uint("generation", NULL, NULL, 0, G_MAXUINT, 0,
		(GParamFlags)(G_PARAM_READABLE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS));
	g_object_class_install_properties(object_class, N_PROPS, props);

	/**
	 * TallowModule::reloaded:
	 * @self: the module
	 * @generation: the new generation (#TallowModule:generation)
	 *
	 * A new build was swapped in: calls through the program's functions
	 * now run its code. Emitted from the module's main context.
	 */
	signals[SIG_RELOADED] = g_signal_new("reloaded", TALLOW_TYPE_MODULE, G_SIGNAL_RUN_LAST,
		0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT);

	/**
	 * TallowModule::reload-failed:
	 * @self: the module
	 * @error: why: #TALLOW_COMPILER_ERROR_FAILED (the program has errors;
	 *   the message is the diagnostic report), _TOOLCHAIN, _LOAD, or
	 *   _RELOAD (not reloadable, or a GType's layout changed)
	 *
	 * A reload was refused; the running code is kept.
	 */
	signals[SIG_RELOAD_FAILED] = g_signal_new("reload-failed", TALLOW_TYPE_MODULE, G_SIGNAL_RUN_LAST,
		0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_ERROR);
}

static void
tallow_module_init(
	TallowModule   *self
){
	self->gens = g_ptr_array_new_with_free_func(generation_free);
	self->monitors = g_ptr_array_new_with_free_func(g_object_unref);
}

TallowModule *
tallow_module_open(
	TallowCompiler *compiler,
	const gchar    *path,
	const gchar    *source,
	const gchar    *so_path,
	gboolean        from_cache,
	gboolean        reloadable,
	GPtrArray      *sources,
	GError        **error
){
	g_autoptr(TallowModule) self = NULL;
	Generation *g;

	self = (TallowModule *)g_object_new(TALLOW_TYPE_MODULE, NULL);
	self->compiler = compiler != NULL ? (TallowCompiler *)g_object_ref(compiler) : NULL;
	self->source_path = g_strdup(path);
	self->source_text = g_strdup(source);
	self->sources = sources != NULL ? sources : g_ptr_array_new_with_free_func(g_free);
	self->reloadable = reloadable;
	self->context = g_main_context_ref_thread_default();
	g = generation_open(so_path, from_cache, reloadable, error);
	if (g == NULL)
		return NULL;
	g_ptr_array_add(self->gens, g);
	return (TallowModule *)g_steal_pointer(&self);
}

const gchar *
tallow_module_get_path(
	TallowModule   *self
){
	g_return_val_if_fail(TALLOW_IS_MODULE(self), NULL);
	return current(self)->path;
}

gboolean
tallow_module_get_from_cache(
	TallowModule   *self
){
	g_return_val_if_fail(TALLOW_IS_MODULE(self), FALSE);
	return current(self)->from_cache;
}

gboolean
tallow_module_get_reloadable(
	TallowModule   *self
){
	g_return_val_if_fail(TALLOW_IS_MODULE(self), FALSE);
	return self->reloadable;
}

guint
tallow_module_get_generation(
	TallowModule   *self
){
	g_return_val_if_fail(TALLOW_IS_MODULE(self), 0);
	return self->generation;
}

GPtrArray *
tallow_module_get_sources(
	TallowModule   *self
){
	g_return_val_if_fail(TALLOW_IS_MODULE(self), NULL);
	return self->sources;
}

gpointer
tallow_module_lookup(
	TallowModule   *self,
	const gchar    *symbol
){
	gpointer address;

	g_return_val_if_fail(TALLOW_IS_MODULE(self), NULL);
	g_return_val_if_fail(symbol != NULL, NULL);
	address = NULL;
	if (!g_module_symbol(current(self)->module, symbol, &address))
		return NULL;
	return address;
}

gboolean
tallow_module_has_main(
	TallowModule   *self
){
	return tallow_module_lookup(self, "main") != NULL;
}

gint
tallow_module_run_main(
	TallowModule   *self,
	GPtrArray      *args,
	GError        **error
){
	TallowMainFunc main_func;
	g_autoptr(GPtrArray) argv = NULL;
	g_autofree gchar *name = NULL;
	gint status;
	guint i;

	g_return_val_if_fail(TALLOW_IS_MODULE(self), -1);
	main_func = (TallowMainFunc)tallow_module_lookup(self, "main");
	if (main_func == NULL) {
		g_set_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_LOAD,
			"%s has no main", tallow_module_get_path(self));
		return -1;
	}

	/* argv[0] is the module's name; the strings stay owned by argv */
	argv = g_ptr_array_new_with_free_func(g_free);
	name = g_path_get_basename(tallow_module_get_path(self));
	g_ptr_array_add(argv, g_strdup(name));
	for (i = 0; args != NULL && i < args->len; i++)
		g_ptr_array_add(argv, g_strdup((const gchar *)g_ptr_array_index(args, i)));
	g_ptr_array_add(argv, NULL);
	/* a program's capability sandbox (0.18) would confine this host for
	 * good: in process, its capabilities are checked but not applied */
	tlw_caps_inhibit();
	status = main_func((int)(argv->len - 1), (char **)argv->pdata);
	return status;
}

/* ---- reload ---- */

/*
 * The swap, at a safe point (an idle on the module's context): every slot
 * of every generation whose function the new build has with the same
 * signature now points at the new implementation. A slot whose function
 * was removed or changed its signature keeps its old code.
 */
static gboolean
apply_pending(
	gpointer    data
){
	TallowModule *self;
	Generation *next;
	g_autoptr(GHashTable) by_name = NULL;
	guint i;
	guint k;

	self = TALLOW_MODULE(data);
	g_clear_pointer(&self->swap_source, g_source_unref);
	next = self->pending;
	self->pending = NULL;
	if (next == NULL)
		return G_SOURCE_REMOVE;

	/* the new build adopts the GTypes earlier builds registered first */
	for (k = 0; k < next->info->n_types; k++)
		if (g_type_from_name(next->info->types[k].name) != 0)
			(void)next->info->types[k].get_type();
	by_name = g_hash_table_new(g_str_hash, g_str_equal);
	for (k = 0; k < next->info->n_fns; k++)
		g_hash_table_insert(by_name, (gpointer)next->info->fns[k].name, (gpointer)&next->info->fns[k]);
	for (i = 0; i < self->gens->len; i++) {
		Generation *g;

		g = (Generation *)g_ptr_array_index(self->gens, i);
		for (k = 0; k < g->info->n_fns; k++) {
			const TlwReloadFn *old;
			const TlwReloadFn *now;

			old = &g->info->fns[k];
			now = (const TlwReloadFn *)g_hash_table_lookup(by_name, old->name);
			if (now != NULL && strcmp(now->signature, old->signature) == 0)
				*old->slot = now->impl;
		}
	}
	/* a build that reopened an earlier shared object (the source went
	 * back) got its own slots back above */
	for (k = 0; k < next->info->n_fns; k++)
		*next->info->fns[k].slot = next->info->fns[k].impl;
	g_ptr_array_add(self->gens, next);
	if (self->pending_sources != NULL) {
		g_clear_pointer(&self->sources, g_ptr_array_unref);
		self->sources = (GPtrArray *)g_steal_pointer(&self->pending_sources);
	}
	self->generation++;
	g_object_notify_by_pspec(G_OBJECT(self), props[PROP_PATH]);
	g_object_notify_by_pspec(G_OBJECT(self), props[PROP_FROM_CACHE]);
	g_object_notify_by_pspec(G_OBJECT(self), props[PROP_GENERATION]);
	g_signal_emit(self, signals[SIG_RELOADED], 0, self->generation);
	return G_SOURCE_REMOVE;
}

/* reports a refused reload: ::reload-failed, then @error for the caller */
static gboolean
refuse(
	TallowModule   *self,
	GError         *why,
	GError        **error
){
	g_signal_emit(self, signals[SIG_RELOAD_FAILED], 0, why);
	g_propagate_error(error, why);
	return FALSE;
}

/*
 * Every GType the new build defines must be unregistered or registered
 * with the same layout; the message names each one that changed.
 */
static gboolean
layouts_compatible(
	TallowModule       *self,
	const Generation   *next,
	GError            **error
){
	g_autoptr(GString) changed = NULL;
	guint k;

	changed = g_string_new(NULL);
	for (k = 0; k < next->info->n_types; k++) {
		const TlwReloadType *t;
		const gchar *have;

		t = &next->info->types[k];
		if (tlw_reload_type_compatible(t->name, t->layout))
			continue;
		have = tlw_reload_type_layout(t->name);
		g_string_append_printf(changed, "\n  %s\n    running: %s\n    new:     %s", t->name,
			have != NULL ? have : "(registered outside a reloadable build)", t->layout);
	}
	if (changed->len == 0)
		return TRUE;
	g_set_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_RELOAD,
		"cannot reload %s: the layout of a registered GType changed (fields, their types or "
		"order, parent, properties, signals or interfaces); the running code is kept:%s",
		self->source_path, changed->str);
	return FALSE;
}

gboolean
tallow_module_reload(
	TallowModule   *self,
	const gchar    *source,
	GError        **error
){
	GError *why;
	g_autofree gchar *so_file = NULL;
	g_autoptr(GPtrArray) sources = NULL;
	Generation *next;
	gboolean from_cache;
	const gchar *text;

	g_return_val_if_fail(TALLOW_IS_MODULE(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);
	why = NULL;
	if (!self->reloadable || self->compiler == NULL) {
		g_set_error(&why, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_RELOAD,
			"%s was not built reloadable (TallowCompiler:reloadable)", self->source_path);
		return refuse(self, why, error);
	}

	/* the new build: the given text, else the files on disk */
	text = source;
	from_cache = FALSE;
	if (!tallow_compiler_build(self->compiler, self->source_path, text, TRUE, &so_file, &from_cache,
			&sources, &why))
		return refuse(self, why, error);
	next = generation_open(so_file, from_cache, TRUE, &why);
	if (next == NULL)
		return refuse(self, why, error);
	if (!layouts_compatible(self, next, &why)) {
		generation_free(next);
		return refuse(self, why, error);
	}

	/* queue the swap; a newer build replaces one still waiting */
	generation_free(self->pending);
	self->pending = next;
	g_clear_pointer(&self->pending_sources, g_ptr_array_unref);
	self->pending_sources = (GPtrArray *)g_steal_pointer(&sources);
	if (source != NULL) {
		g_free(self->source_text);
		self->source_text = g_strdup(source);
	}
	if (self->swap_source == NULL) {
		self->swap_source = g_idle_source_new();
		g_source_set_priority(self->swap_source, G_PRIORITY_DEFAULT);
		g_source_set_static_name(self->swap_source, "[tallow] module reload");
		g_source_set_callback(self->swap_source, apply_pending, g_object_ref(self), g_object_unref);
		g_source_attach(self->swap_source, self->context);
	}
	return TRUE;
}

/* ---- watch ---- */

static void arm_monitors(TallowModule *self);

/* the debounce elapsed: rebuild; the signals carry the outcome */
static gboolean
watch_fire(
	gpointer    data
){
	TallowModule *self;

	self = TALLOW_MODULE(data);
	g_clear_pointer(&self->debounce, g_source_unref);
	if (!self->watching)
		return G_SOURCE_REMOVE;
	/* a rejected build is reported through ::reload-failed */
	if (tallow_module_reload(self, NULL, NULL) && self->pending_sources != NULL) {
		/* follow the new import set now (the swap adopts it later) */
		GPtrArray *keep;

		keep = self->sources;
		self->sources = self->pending_sources;
		arm_monitors(self);
		self->sources = keep;
	}
	return G_SOURCE_REMOVE;
}

static void
on_source_changed(
	GFileMonitor       *monitor,
	GFile              *file,
	GFile              *other,
	GFileMonitorEvent   event,
	gpointer            data
){
	TallowModule *self;

	(void)monitor;
	(void)file;
	(void)other;
	self = TALLOW_MODULE(data);
	if (event == G_FILE_MONITOR_EVENT_ATTRIBUTE_CHANGED || !self->watching)
		return;
	/* a burst of events (write, rename, attributes) becomes one rebuild */
	if (self->debounce != NULL) {
		g_source_destroy(self->debounce);
		g_clear_pointer(&self->debounce, g_source_unref);
	}
	self->debounce = g_timeout_source_new(TALLOW_WATCH_DEBOUNCE_MS);
	g_source_set_static_name(self->debounce, "[tallow] watch debounce");
	g_source_set_callback(self->debounce, watch_fire, g_object_ref(self), g_object_unref);
	g_source_attach(self->debounce, self->context);
}

/* one monitor per source file (each watches its directory for renames) */
static void
arm_monitors(
	TallowModule   *self
){
	guint i;

	g_ptr_array_set_size(self->monitors, 0);
	g_main_context_push_thread_default(self->context);
	for (i = 0; i < self->sources->len; i++) {
		g_autoptr(GFile) file = NULL;
		GFileMonitor *mon;

		file = g_file_new_for_path((const gchar *)g_ptr_array_index(self->sources, i));
		mon = g_file_monitor_file(file, G_FILE_MONITOR_NONE, NULL, NULL);
		if (mon == NULL)
			continue;
		g_signal_connect_object(mon, "changed", G_CALLBACK(on_source_changed), self, (GConnectFlags)0);
		g_ptr_array_add(self->monitors, mon);
	}
	g_main_context_pop_thread_default(self->context);
}

gboolean
tallow_module_watch(
	TallowModule   *self,
	GError        **error
){
	g_return_val_if_fail(TALLOW_IS_MODULE(self), FALSE);
	if (!self->reloadable) {
		g_set_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_RELOAD,
			"%s was not built reloadable (TallowCompiler:reloadable)", self->source_path);
		return FALSE;
	}
	if (self->source_text != NULL) {
		g_set_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_RELOAD,
			"%s was loaded from source text; only a file load can be watched", self->source_path);
		return FALSE;
	}
	if (self->watching)
		return TRUE;
	self->watching = TRUE;
	arm_monitors(self);
	return TRUE;
}

void
tallow_module_unwatch(
	TallowModule   *self
){
	g_return_if_fail(TALLOW_IS_MODULE(self));
	self->watching = FALSE;
	clear_monitors(self);
}
