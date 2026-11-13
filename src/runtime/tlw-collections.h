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
 * tlw_carray_data: (skip)
 * @data: (nullable): the data of a Tallow array (a GArray's data or a
 *   GPtrArray's pdata), %NULL while it is empty
 *
 * The pointer a C array argument of a GIR call gets: @data, or for an
 * empty array a valid pointer to nothing (a C function may check its
 * data for %NULL before it looks at the length; GLib leaves an empty
 * array's data %NULL). Since 0.25.1.
 *
 * Returns: (transfer none): @data, or a static empty buffer
 */
gpointer
tlw_carray_data(
	gpointer        data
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

/**
 * TlwElemKind:
 * @TLW_ELEM_STRING: elements are strings (g_strdup / g_free)
 * @TLW_ELEM_OBJECT: elements are GObjects (g_object_ref / g_object_unref)
 *
 * The element kinds GIR containers are converted with.
 */
typedef enum
{
	TLW_ELEM_STRING = 0,
	TLW_ELEM_OBJECT = 1
} TlwElemKind;

/**
 * TlwTransfer:
 * @TLW_TRANSFER_NONE: the caller owns nothing
 * @TLW_TRANSFER_CONTAINER: the caller owns the container, not the elements
 * @TLW_TRANSFER_FULL: the caller owns the container and the elements
 *
 * GIR transfer-ownership of a container.
 */
typedef enum
{
	TLW_TRANSFER_NONE = 0,
	TLW_TRANSFER_CONTAINER = 1,
	TLW_TRANSFER_FULL = 2
} TlwTransfer;

/**
 * tlw_list_to_array: (skip)
 * @list: (nullable): a GList or GSList
 * @slist: whether @list is a GSList
 * @kind: the element kind
 * @transfer: what the caller owns of @list
 *
 * Converts a GIR list into a Tallow array owning its elements: owned
 * elements move over, borrowed ones are copied; an owned list is freed.
 *
 * Returns: (transfer full): a new array
 */
GPtrArray *
tlw_list_to_array(
	gpointer        list,
	gboolean        slist,
	TlwElemKind     kind,
	TlwTransfer     transfer
);

/**
 * tlw_array_to_list: (skip)
 * @a: (nullable): a Tallow array
 * @slist: build a GSList instead of a GList
 *
 * A list of @a's elements (borrowed) for a C function that takes a list;
 * free it with g_list_free() / g_slist_free().
 *
 * Returns: a new list (a GList or GSList the caller frees, elements
 *   borrowed)
 */
gpointer
tlw_array_to_list(
	GPtrArray      *a,
	gboolean        slist
);

/**
 * tlw_ptr_array_adopt: (skip)
 * @a: (nullable): a GPtrArray from a GIR call
 * @kind: the element kind
 * @transfer: what the caller owns of @a
 *
 * Makes a GIR pointer array a Tallow array that owns its elements.
 *
 * Returns: (transfer full): @a itself (container or full transfer) or a
 *   copy (none)
 */
GPtrArray *
tlw_ptr_array_adopt(
	GPtrArray      *a,
	TlwElemKind     kind,
	TlwTransfer     transfer
);

/**
 * tlw_hash_to_map: (skip)
 * @h: (nullable): a GHashTable with string keys from a GIR call
 * @kind: the value kind
 * @transfer: what the caller owns of @h
 *
 * Copies a GIR hash table into a Tallow `{str: V}` map; an owned table
 * is released afterwards.
 *
 * Returns: (transfer full): a new map
 */
GHashTable *
tlw_hash_to_map(
	GHashTable     *h,
	TlwElemKind     kind,
	TlwTransfer     transfer
);

/**
 * tlw_array_new_clear: (skip)
 * @elem_size: the size of one element
 * @clear: called with a pointer to each element that is removed
 *
 * A zero-filled GArray of values that own memory (Tallow tuples with
 * owned strings or objects), cleared on removal and when freed.
 *
 * Returns: (transfer full): a new array
 */
GArray *
tlw_array_new_clear(
	gsize           elem_size,
	GDestroyNotify  clear
);

G_END_DECLS

#endif /* TLW_COLLECTIONS_H */
