/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tallow-rt.h - umbrella header of libtallow-rt, the runtime every program
 * rendered by tallow0 / tallow links against.
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 *
 * The runtime is deliberately thin: GLib already provides almost
 * everything generated code needs. What lives here is glue the lowering
 * table refers to by name: scalar optionals, bounds-checked indexing,
 * string helpers with Tallow semantics, a string builder, file and
 * argument helpers, and the error domain used by `fail(...)`.
 *
 * Include only this header.
 */

#ifndef TALLOW_RT_H
#define TALLOW_RT_H

#define TALLOW_RT_INSIDE

#include <glib.h>
#include <glib-object.h>
#include <gio/gio.h>

#include "tlw-types.h"
#include "tlw-core.h"
#include "tlw-str.h"
#include "tlw-buf.h"
#include "tlw-collections.h"
#include "tlw-io.h"
#include "tlw-closure.h"
#include "tlw-sh.h"
#include "tlw-math.h"
#include "tlw-secret.h"
#include "tlw-uuid.h"
#include "tlw-num.h"
#include "tlw-prop.h"
#include "tlw-caps.h"
#include "tlw-gdb.h"
#include "tlw-reload.h"

#undef TALLOW_RT_INSIDE

#endif /* TALLOW_RT_H */
