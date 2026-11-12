/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-gdb.c - the gdb pretty-printers, embedded in libtallow-rt.
 *
 * An inline-script entry (kind 4) of .debug_gdb_scripts: the script's
 * name on the first line, then the text of src/gdb/tallow_gdb.py, pulled
 * in by the assembler at build time (TLW_GDB_SCRIPT_FILE, set by
 * rules.mk). gdb runs it for every object that carries the section, on the
 * auto-load safe path. See tlw-gdb.h and docs/compiler/debugging.org.
 */

#include "tallow-rt.h"

const gchar tlw_gdb_script_anchor = 0;

#if defined(TLW_GDB_SCRIPT_FILE) && defined(__ELF__)
__asm__(
	".pushsection \".debug_gdb_scripts\", \"MS\", %progbits, 1\n"
	".byte 4\n"
	".ascii \"tallow_gdb.py\\n\"\n"
	".incbin \"" TLW_GDB_SCRIPT_FILE "\"\n"
	".byte 0\n"
	".popsection\n"
);
#endif
