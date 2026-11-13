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
 *
 * The library is written in Tallow (src/compiler/libtallow/lib.tlw); its
 * API is the generated tallow-api.h, which this header includes.
 */

#ifndef TALLOW_H
#define TALLOW_H

#define TALLOW_INSIDE
#include "tallow-api.h"
#undef TALLOW_INSIDE

#endif /* TALLOW_H */
