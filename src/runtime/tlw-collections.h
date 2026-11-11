/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-collections.h - helpers for `[T]` (GPtrArray / GArray) and
 * `{K: V}` (GHashTable) that are awkward to spell inline.
 *
 * Most array and map operations lower straight to GLib calls; only the
 * operations needing a statement or a check live here.
 */

#if !defined(TALLOW_RT_INSIDE) && !defined(TALLOW_RT_COMPILATION)
#error "Only <tallow-rt.h> can be included directly."
#endif

#ifndef TLW_COLLECTIONS_H
#define TLW_COLLECTIONS_H

#include <glib.h>

G_BEGIN_DECLS

/**
 * tlw_ptr_array_set: (skip)
 * @array: a pointer array
 * @index: bounds-checked index
 * @value: (transfer full): new element
 *
 * `xs[i] = v` for pointer arrays: frees the old element with the array's
 * free function, then stores @value.
 */
void
tlw_ptr_array_set(
	GPtrArray  *array,
	gint64      index,
	gpointer    value
);

/**
 * tlw_ptr_array_pop: (skip)
 * @array: a non-empty pointer array
 *
 * `xs.pop()`: removes the last element and hands it to the caller without
 * freeing it.
 *
 * Returns: (transfer full): the removed element
 */
gpointer
tlw_ptr_array_pop(
	GPtrArray  *array
);

/**
 * tlw_ptr_array_last: (skip)
 * @array: a non-empty pointer array
 *
 * Returns: (transfer none): the last element
 */
gpointer
tlw_ptr_array_last(
	GPtrArray  *array
);

/**
 * tlw_ptr_array_insert: (skip)
 * @array: a pointer array
 * @index: position in [0, len]
 * @value: (transfer full): element
 */
void
tlw_ptr_array_insert(
	GPtrArray  *array,
	gint64      index,
	gpointer    value
);

/**
 * tlw_ptr_array_remove: (skip)
 * @array: a pointer array
 * @index: bounds-checked index
 *
 * Removes and frees the element at @index, keeping order.
 */
void
tlw_ptr_array_remove(
	GPtrArray  *array,
	gint64      index
);

/**
 * tlw_array_pop_check:
 * @len: current length
 *
 * Panics when popping from an empty array.
 *
 * Returns: the index of the last element
 */
guint
tlw_array_pop_check(
	guint       len
);

/**
 * tlw_str_map_new:
 * @value_free: (nullable): free function for values
 *
 * Returns: (transfer full): a map with owned string keys
 */
GHashTable *
tlw_str_map_new(
	GDestroyNotify  value_free
);

/**
 * tlw_i64_map_new:
 * @value_free: (nullable): free function for values
 *
 * Returns: (transfer full): a map with boxed gint64 keys
 */
GHashTable *
tlw_i64_map_new(
	GDestroyNotify  value_free
);

/**
 * tlw_map_keys_sorted:
 * @map: a map with string keys
 *
 * Deterministic key order for code generation and printing.
 *
 * Returns: (transfer full) (element-type utf8): borrowed keys, sorted
 *   bytewise; the array does not own them
 */
GPtrArray *
tlw_map_keys_sorted(
	GHashTable     *map
);

/**
 * tlw_map_i64_keys_sorted:
 * @map: a map with gint64 keys
 *
 * Returns: (transfer full) (element-type gint64): the keys, ascending
 */
GArray *
tlw_map_i64_keys_sorted(
	GHashTable     *map
);

/**
 * tlw_carray_to_garray: (skip)
 * @data: (nullable): a C array of @n elements of @elem_size bytes
 * @n: the number of elements
 * @elem_size: the size of one element
 * @steal: free @data with g_free() after copying (a transfer-full array)
 *
 * Copies a C array of scalars (a GIR out parameter or result) into the
 * GArray a Tallow `[T]` uses. %NULL is an empty array.
 *
 * Returns: (transfer full): a new GArray (its element type is the
 *   caller's; not usable from bindings)
 */
GArray *
tlw_carray_to_garray(
	gpointer        data,
	gsize           n,
	gsize           elem_size,
	gboolean        steal
);

/**
 * tlw_strv_to_array:
 * @v: (nullable) (array length=n): strings
 * @n: the number of strings, or -1 when @v is %NULL-terminated
 * @steal: take the strings and free the container (a transfer-full
 *   array); otherwise the strings are copied
 *
 * Converts a C string array into a Tallow `[str]` (a GPtrArray owning its
 * strings). %NULL is an empty array.
 *
 * Returns: (transfer full) (element-type utf8): a new array
 */
GPtrArray *
tlw_strv_to_array(
	gchar         **v,
	gssize          n,
	gboolean        steal
);

/**
 * tlw_strv_borrow:
 * @a: (nullable) (element-type utf8): a Tallow `[str]`
 *
 * A %NULL-terminated view of @a's strings for a C function that takes a
 * string vector. The strings stay owned by @a; free only the vector.
 *
 * Returns: (transfer container): a new vector; g_free() it
 */
gchar **
tlw_strv_borrow(
	GPtrArray      *a
);

G_END_DECLS

#endif /* TLW_COLLECTIONS_H */
