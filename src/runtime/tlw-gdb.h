/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-gdb.h - load the gdb pretty-printers with every Tallow program.
 *
 * libtallow-rt carries the printers (src/gdb/tallow_gdb.py) in its
 * .debug_gdb_scripts section, which gdb runs when it loads the object
 * (once the object is on the auto-load safe path). Every file that
 * includes <tallow-rt.h> refers to tlw_gdb_script_anchor, so even a
 * program that links the static runtime and calls nothing in it pulls in
 * the object that holds the section. docs/compiler/debugging.org.
 */

#if !defined(TALLOW_RT_INSIDE) && !defined(TALLOW_RT_COMPILATION)
#error "Only <tallow-rt.h> can be included directly."
#endif

#ifndef TLW_GDB_H
#define TLW_GDB_H

#include <glib.h>

G_BEGIN_DECLS

/**
 * tlw_gdb_script_anchor: (skip)
 *
 * A byte in the object that holds the gdb script section; referring to it
 * links that object in.
 */
extern const gchar tlw_gdb_script_anchor;

#if defined(__GNUC__) && !defined(TALLOW_RT_COMPILATION)
/* one reference per translation unit keeps the script in the program */
static const gchar *const tlw_gdb_script_ref __attribute__((used)) G_GNUC_UNUSED = &tlw_gdb_script_anchor;
#endif

G_END_DECLS

#endif /* TLW_GDB_H */
