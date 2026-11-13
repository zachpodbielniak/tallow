/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * A C consumer of lib_api.tlw through its --public-header: the
 * G_DECLARE-style macros, an opaque class (no fields in the header), the
 * GEnum and its nicks, the error domain, a read-only property, a setter
 * the module wrote itself (NULL restores the default, with one notify),
 * a private boxed constructor, and an @error_result function.
 */
#include "lib_api.api.h"
#include <stdio.h>
#include <string.h>

static void
on_notify(
	GObject        *obj,
	GParamSpec     *pspec,
	gpointer        data
){
	(void)obj;
	printf("notify %s\n", g_param_spec_get_name(pspec));
	(*(gint *)data)++;
}

static void
on_sold(
	ShopStore      *store,
	guint           count,
	gpointer        data
){
	(void)store;
	(void)data;
	printf("sold signal %u\n", count);
}

int
main(
	void
){
	g_autoptr(ShopStore) s = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(ShopItem) copy = NULL;
	g_autofree gchar *name = NULL;
	GParamSpec *ps;
	GEnumClass *ec;
	ShopMode mode;
	gint notified;
	gint n;

	/* g_object_new runs the field defaults too */
	s = (ShopStore *)g_object_new(SHOP_TYPE_STORE, NULL);
	g_object_get(s, "name", &name, "mode", &mode, NULL);
	printf("%s %d is-store=%d mode=%d\n", name, shop_store_get_open(s), SHOP_IS_STORE(s), mode == SHOP_MODE_LATE);

	/* the GEnum and its nicks */
	ec = (GEnumClass *)g_type_class_ref(SHOP_TYPE_MODE);
	printf("nick %s\n", g_enum_get_value(ec, SHOP_MODE_EARLY)->value_nick);
	g_type_class_unref(ec);

	/* a read-only property; a setter of the module's own */
	ps = g_object_class_find_property(G_OBJECT_GET_CLASS(s), "sales");
	printf("sales writable=%d\n", (ps->flags & G_PARAM_WRITABLE) != 0);
	notified = 0;
	g_signal_connect(s, "notify", G_CALLBACK(on_notify), &notified);
	g_object_set(s, "name", "big", NULL);
	shop_store_set_name(s, NULL);
	printf("name %s, %d notifications\n", shop_store_get_name(s), notified);

	/* @error_result(-1) and the error domain */
	n = shop_store_sell(s, &error);
	printf("sell %d %s\n", n, g_error_matches(error, SHOP_SHOP_ERROR, SHOP_SHOP_ERROR_EMPTY) ? error->message : "?");
	g_clear_error(&error);
	g_signal_connect(SHOP_STORE(s), "sold", G_CALLBACK(on_sold), NULL);
	shop_store_stock(s, "apple", 4);
	n = shop_store_sell(s, &error);
	printf("sell %d, sales %u\n", n, shop_store_get_sales(s));

	/* the boxed type copies */
	{
		ShopItem item = { (gchar *)"pear", 2 };

		copy = shop_item_copy(&item);
		printf("copy %s %d %s\n", copy->name, copy->count, g_type_name(SHOP_TYPE_ITEM));
	}
	return 0;
}
