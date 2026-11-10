/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tallow.h - libtallow: the Tallow compiler as a GObject library.
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 *
 * Check, render and load Tallow programs from C (or any GObject
 * Introspection language): TallowCompiler renders a program to C, and
 * loads it by compiling that C to a shared object in process with
 * libgccjit (or a gcc subprocess) and opening it as a TallowModule.
 */

#ifndef TALLOW_H
#define TALLOW_H

#define TALLOW_INSIDE
#include "tallow-module.h"
#include "tallow-compiler.h"
#undef TALLOW_INSIDE

#endif /* TALLOW_H */
