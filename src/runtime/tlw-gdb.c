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

/*
 * One runtime per process (0.25.1). This object is linked into every
 * program (tlw-gdb.h refers to the anchor above from every file that
 * includes <tallow-rt.h>), so it is where each copy of the runtime
 * announces itself: libtallow and libtallow-suet link the shared
 * libtallow-rt, and a program that also carries the static one has two,
 * whose GTypes (TlwClosure) and state (the capability sandbox, the
 * output hooks) are not shared. The first copy to start leaves a marker
 * on G_TYPE_OBJECT's qdata (process-wide, in GObject); a second warns.
 */
static const gchar tlw_rt_copy_marker = 0;

static void tlw_rt_check_single_copy(void) __attribute__((constructor));

static void
tlw_rt_check_single_copy(
	void
){
	GQuark key;
	gpointer first;

	key = g_quark_from_static_string("tallow-rt-copy");
	first = g_type_get_qdata(G_TYPE_OBJECT, key);
	if (first == NULL) {
		g_type_set_qdata(G_TYPE_OBJECT, key, (gpointer)&tlw_rt_copy_marker);
		return;
	}
	if (first != (gpointer)&tlw_rt_copy_marker)
		g_warning("libtallow-rt is loaded twice in this process (a static copy and libtallow-rt-1.0.so, as when "
			"a program linked with libtallow-rt-1.0.a also links libtallow-suet or libtallow); they share no "
			"types or state: link the shared runtime, -ltallow-rt-1.0 (docs/reference/runtime.org)");
}
