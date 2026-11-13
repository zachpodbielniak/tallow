/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-collections.c - array and map helpers.
 */

#ifndef TALLOW_RT_COMPILATION
#define TALLOW_RT_COMPILATION
#endif
#include "tallow-rt.h"

#include <string.h>

void
tlw_ptr_array_set(
	GPtrArray  *array,
	gint64      index,
	gpointer    value
){
	guint i;
	gpointer old;

	i = tlw_index(index, array->len);
	old = array->pdata[i];
	array->pdata[i] = value;
	/* free the replaced element the same way the array would; the
	 * free function is not public, so steal it through a remove of a
	 * placeholder slot */
	if (old != NULL && old != value) {
		g_ptr_array_add(array, old);
		g_ptr_array_remove_index(array, array->len - 1);
	}
}

gpointer
tlw_ptr_array_pop(
	GPtrArray  *array
){
	return g_ptr_array_steal_index(array, tlw_array_pop_check(array->len));
}

gpointer
tlw_ptr_array_last(
	GPtrArray  *array
){
	return g_ptr_array_index(array, tlw_array_pop_check(array->len));
}

void
tlw_ptr_array_insert(
	GPtrArray  *array,
	gint64      index,
	gpointer    value
){
	if (index < 0 || (guint64)index > (guint64)array->len)
		tlw_panic("insert index out of range");
	g_ptr_array_insert(array, (gint)index, value);
}

void
tlw_ptr_array_remove(
	GPtrArray  *array,
	gint64      index
){
	g_ptr_array_remove_index(array, tlw_index(index, array->len));
}

guint
tlw_array_pop_check(
	guint       len
){
	if (len == 0)
		tlw_panic("pop/last on an empty array");
	return len - 1;
}

GHashTable *
tlw_str_map_new(
	GDestroyNotify  value_free
){
	return g_hash_table_new_full(g_str_hash, g_str_equal, g_free, value_free);
}

GHashTable *
tlw_i64_map_new(
	GDestroyNotify  value_free
){
	return g_hash_table_new_full(tlw_i64_hash, tlw_i64_equal, g_free, value_free);
}

GPtrArray *
tlw_map_keys_sorted(
	GHashTable     *map
){
	GPtrArray *keys;
	GHashTableIter it;
	gpointer k;

	keys = g_ptr_array_sized_new(g_hash_table_size(map));
	g_hash_table_iter_init(&it, map);
	while (g_hash_table_iter_next(&it, &k, NULL))
		g_ptr_array_add(keys, k);
	tlw_str_array_sort(keys);
	return keys;
}

static gint
cmp_i64(
	gconstpointer   a,
	gconstpointer   b
){
	gint64 x;
	gint64 y;

	x = *(const gint64 *)a;
	y = *(const gint64 *)b;
	return (x > y) - (x < y);
}

GArray *
tlw_map_i64_keys_sorted(
	GHashTable     *map
){
	GArray *keys;
	GHashTableIter it;
	gpointer k;

	keys = g_array_sized_new(FALSE, FALSE, sizeof(gint64), g_hash_table_size(map));
	g_hash_table_iter_init(&it, map);
	while (g_hash_table_iter_next(&it, &k, NULL))
		g_array_append_val(keys, *(gint64 *)k);
	g_array_sort(keys, cmp_i64);
	return keys;
}

/* an empty array's data: aligned for any element type, never written
 * (the length passed with it is 0) */
static const guint64 tlw_empty_carray[1] = { 0 };

gpointer
tlw_carray_data(
	gpointer        data
){
	return data != NULL ? data : (gpointer)tlw_empty_carray;
}

/* a C array of scalars -> GArray; NULL is empty */
GArray *
tlw_carray_to_garray(
	gpointer        data,
	gsize           n,
	gsize           elem_size,
	gboolean        steal
){
	GArray *a;

	a = g_array_sized_new(FALSE, TRUE, (guint)elem_size, (guint)n);
	if (data != NULL && n > 0)
		g_array_append_vals(a, data, (guint)n);
	if (steal)
		g_free(data);
	return a;
}

/* a C string array -> [str]; with steal the strings move over */
GPtrArray *
tlw_strv_to_array(
	gchar         **v,
	gssize          n,
	gboolean        steal
){
	GPtrArray *a;
	gsize count;
	gsize i;

	/* count a NULL-terminated vector */
	count = 0;
	if (v != NULL) {
		if (n >= 0)
			count = (gsize)n;
		else
			while (v[count] != NULL)
				count++;
	}
	a = g_ptr_array_new_full((guint)count, g_free);
	for (i = 0; i < count; i++) {
		if (steal)
			g_ptr_array_add(a, v[i]);
		else
			g_ptr_array_add(a, g_strdup(v[i]));
	}
	/* the container of a stolen vector (its strings now belong to a) */
	if (steal)
		g_free(v);
	return a;
}

/* a NULL-terminated borrowed view of a [str] */
gchar **
tlw_strv_borrow(
	GPtrArray      *a
){
	gchar **v;
	guint len;
	guint i;

	len = a != NULL ? a->len : 0;
	v = g_new0(gchar *, len + 1);
	for (i = 0; i < len; i++)
		v[i] = (gchar *)g_ptr_array_index(a, i);
	return v;
}

/* the copy and free functions of an element kind */
static gpointer
elem_copy(
	gpointer        v,
	TlwElemKind     kind
){
	if (v == NULL)
		return NULL;
	if (kind == TLW_ELEM_OBJECT)
		return g_object_ref(v);
	return g_strdup((const gchar *)v);
}

static GDestroyNotify
elem_free(
	TlwElemKind     kind
){
	if (kind == TLW_ELEM_OBJECT)
		return g_object_unref;
	return g_free;
}

/* GList / GSList -> [T]; GSList's data and next sit where GList's do */
GPtrArray *
tlw_list_to_array(
	gpointer        list,
	gboolean        slist,
	TlwElemKind     kind,
	TlwTransfer     transfer
){
	GPtrArray *a;
	GSList *l;

	a = g_ptr_array_new_with_free_func(elem_free(kind));
	for (l = (GSList *)list; l != NULL; l = l->next) {
		if (transfer == TLW_TRANSFER_FULL)
			g_ptr_array_add(a, l->data);
		else
			g_ptr_array_add(a, elem_copy(l->data, kind));
	}
	/* the list cells are ours unless nothing was transferred */
	if (transfer != TLW_TRANSFER_NONE) {
		if (slist)
			g_slist_free((GSList *)list);
		else
			g_list_free((GList *)list);
	}
	return a;
}

/* [T] -> a list of borrowed elements, in order */
gpointer
tlw_array_to_list(
	GPtrArray      *a,
	gboolean        slist
){
	GList *gl;
	GSList *sl;
	guint i;

	gl = NULL;
	sl = NULL;
	if (a == NULL)
		return NULL;
	/* prepend from the end keeps it O(n) and in order */
	for (i = a->len; i > 0; i--) {
		if (slist)
			sl = g_slist_prepend(sl, g_ptr_array_index(a, i - 1));
		else
			gl = g_list_prepend(gl, g_ptr_array_index(a, i - 1));
	}
	if (slist)
		return sl;
	return gl;
}

/* a GIR GPtrArray -> a Tallow array owning its elements */
GPtrArray *
tlw_ptr_array_adopt(
	GPtrArray      *a,
	TlwElemKind     kind,
	TlwTransfer     transfer
){
	GPtrArray *copy;
	guint i;

	if (a == NULL)
		return g_ptr_array_new_with_free_func(elem_free(kind));
	if (transfer == TLW_TRANSFER_NONE) {
		copy = g_ptr_array_new_full(a->len, elem_free(kind));
		for (i = 0; i < a->len; i++)
			g_ptr_array_add(copy, elem_copy(g_ptr_array_index(a, i), kind));
		return copy;
	}
	/* a container transfer: the elements still belong to someone else */
	if (transfer == TLW_TRANSFER_CONTAINER)
		for (i = 0; i < a->len; i++)
			a->pdata[i] = elem_copy(a->pdata[i], kind);
	g_ptr_array_set_free_func(a, elem_free(kind));
	return a;
}

/* a GIR GHashTable (string keys) -> a Tallow map, copied */
GHashTable *
tlw_hash_to_map(
	GHashTable     *h,
	TlwElemKind     kind,
	TlwTransfer     transfer
){
	GHashTable *m;
	GHashTableIter it;
	gpointer k;
	gpointer v;

	m = tlw_str_map_new(elem_free(kind));
	if (h == NULL)
		return m;
	g_hash_table_iter_init(&it, h);
	while (g_hash_table_iter_next(&it, &k, &v))
		g_hash_table_insert(m, g_strdup((const gchar *)k), elem_copy(v, kind));
	if (transfer != TLW_TRANSFER_NONE)
		g_hash_table_unref(h);
	return m;
}

/* a GArray of owning values (tuples) that clears each one it drops */
GArray *
tlw_array_new_clear(
	gsize           elem_size,
	GDestroyNotify  clear
){
	GArray *a;

	a = g_array_new(FALSE, TRUE, (guint)elem_size);
	g_array_set_clear_func(a, clear);
	return a;
}
