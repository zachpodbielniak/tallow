/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-closure.h - the runtime value behind Tallow function types.
 *
 * A `fn(A, B) -> R` value is a reference-counted TlwClosure: a C function
 * whose first parameter is the environment, the environment itself and
 * the function that frees it. Generated code stores the function as a
 * GCallback and casts it back to its exact type at the call, so no call
 * goes through a mismatched function pointer.
 */

#if !defined(TALLOW_RT_INSIDE) && !defined(TALLOW_RT_COMPILATION)
#error "Only <tallow-rt.h> can be included directly."
#endif

#ifndef TLW_CLOSURE_H
#define TLW_CLOSURE_H

#include <glib.h>
#include <glib-object.h>

G_BEGIN_DECLS

/**
 * TlwClosure:
 * @ref_count: references held
 * @fn: the code, `R (*)(gpointer env, A, B)` stored as a #GCallback
 * @env: (nullable): the captured environment
 * @env_free: (nullable): frees @env when the last reference goes
 *
 * A Tallow function value.
 */
typedef struct _TlwClosure TlwClosure;
struct _TlwClosure
{
	gint            ref_count;
	GCallback       fn;
	gpointer        env;
	GDestroyNotify  env_free;
};

GType
tlw_closure_get_type(
	void
) G_GNUC_CONST;

/**
 * tlw_closure_new: (skip)
 * @fn: the code
 * @env: (nullable) (transfer full): the environment
 * @env_free: (nullable): how to free @env
 *
 * Returns: (transfer full): a closure with one reference
 */
TlwClosure *
tlw_closure_new(
	GCallback       fn,
	gpointer        env,
	GDestroyNotify  env_free
);

/**
 * tlw_closure_ref:
 * @self: a closure
 *
 * Returns: (transfer full): @self with one more reference
 */
TlwClosure *
tlw_closure_ref(
	TlwClosure  *self
);

/**
 * tlw_closure_unref:
 * @self: (transfer full): a closure
 *
 * Drops a reference; the last one frees the environment.
 */
void
tlw_closure_unref(
	TlwClosure  *self
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(TlwClosure, tlw_closure_unref)

G_END_DECLS

#endif /* TLW_CLOSURE_H */
