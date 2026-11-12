/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tallow-module.c - TallowModule: a loaded Tallow program.
 *
 * A thin GObject over GModule. The shared object is opened with
 * G_MODULE_BIND_LOCAL so every program keeps its own symbols (two programs
 * both define `main` and the same helper names) and closed when the last
 * reference goes.
 */

#define TALLOW_COMPILATION
#include "tallow-compiler.h"
#include "tallow-private.h"

#include <gmodule.h>
#include <tallow-rt.h>

struct _TallowModule
{
	GObject     parent_instance;
	gchar      *path;
	GModule    *module;
	gboolean    from_cache;
};

G_DEFINE_FINAL_TYPE(TallowModule, tallow_module, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_PATH,
	PROP_FROM_CACHE,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

/* the generated program's entry point */
typedef int (*TallowMainFunc)(int argc, char **argv);

static void
tallow_module_finalize(
	GObject    *object
){
	TallowModule *self;

	self = TALLOW_MODULE(object);
	if (self->module != NULL)
		g_module_close(self->module);
	g_free(self->path);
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
		g_value_set_string(value, self->path);
		break;
	case PROP_FROM_CACHE:
		g_value_set_boolean(value, self->from_cache);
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
	object_class->finalize = tallow_module_finalize;
	object_class->get_property = tallow_module_get_property;

	/**
	 * TallowModule:path:
	 *
	 * The shared object's path.
	 */
	props[PROP_PATH] = g_param_spec_string("path", NULL, NULL, NULL,
		(GParamFlags)(G_PARAM_READABLE | G_PARAM_STATIC_STRINGS));

	/**
	 * TallowModule:from-cache:
	 *
	 * Whether the shared object came from the cache.
	 */
	props[PROP_FROM_CACHE] = g_param_spec_boolean("from-cache", NULL, NULL, FALSE,
		(GParamFlags)(G_PARAM_READABLE | G_PARAM_STATIC_STRINGS));
	g_object_class_install_properties(object_class, N_PROPS, props);
}

static void
tallow_module_init(
	TallowModule   *self
){
	(void)self;
}

TallowModule *
tallow_module_open(
	const gchar    *path,
	gboolean        from_cache,
	GError        **error
){
	g_autoptr(TallowModule) self = NULL;

	self = (TallowModule *)g_object_new(TALLOW_TYPE_MODULE, NULL);
	self->path = g_strdup(path);
	self->from_cache = from_cache;
	self->module = g_module_open(path, (GModuleFlags)(G_MODULE_BIND_LAZY | G_MODULE_BIND_LOCAL));
	if (self->module == NULL) {
		g_set_error(error, TALLOW_COMPILER_ERROR, TALLOW_COMPILER_ERROR_LOAD,
			"cannot load %s: %s", path, g_module_error());
		return NULL;
	}
	return (TallowModule *)g_steal_pointer(&self);
}

const gchar *
tallow_module_get_path(
	TallowModule   *self
){
	g_return_val_if_fail(TALLOW_IS_MODULE(self), NULL);
	return self->path;
}

gboolean
tallow_module_get_from_cache(
	TallowModule   *self
){
	g_return_val_if_fail(TALLOW_IS_MODULE(self), FALSE);
	return self->from_cache;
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
	if (!g_module_symbol(self->module, symbol, &address))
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
			"%s has no main", self->path);
		return -1;
	}

	/* argv[0] is the module's name; the strings stay owned by argv */
	argv = g_ptr_array_new_with_free_func(g_free);
	name = g_path_get_basename(self->path);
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
