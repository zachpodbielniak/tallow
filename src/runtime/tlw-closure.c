/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-closure.c - reference-counted function values.
 */

#ifndef TALLOW_RT_COMPILATION
#define TALLOW_RT_COMPILATION
#endif
#include "tallow-rt.h"

G_DEFINE_BOXED_TYPE(TlwClosure, tlw_closure, tlw_closure_ref, tlw_closure_unref)

TlwClosure *
tlw_closure_new(
	GCallback       fn,
	gpointer        env,
	GDestroyNotify  env_free
){
	TlwClosure *self;

	self = g_new0(TlwClosure, 1);
	self->ref_count = 1;
	self->fn = fn;
	self->env = env;
	self->env_free = env_free;
	return self;
}

TlwClosure *
tlw_closure_ref(
	TlwClosure  *self
){
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
tlw_closure_unref(
	TlwClosure  *self
){
	if (self == NULL)
		return;
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	/* the environment goes with the last reference */
	if (self->env_free != NULL && self->env != NULL)
		self->env_free(self->env);
	g_free(self);
}
