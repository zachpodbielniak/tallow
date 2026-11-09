/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw0-emit.h - gnu89 C emitter for a checked Tallow program.
 */

#ifndef TLW0_EMIT_H
#define TLW0_EMIT_H

#include "tlw0-check.h"

G_BEGIN_DECLS

/**
 * Tlw0EmitOptions:
 * @line_directives: emit `#line` for inline C bodies so GCC errors point
 *   into the `.tlw` file (off for golden files)
 * @out_name: name of the generated `.c` (for restoring `#line`)
 */
typedef struct
{
	gboolean     line_directives;
	const gchar *out_name;
} Tlw0EmitOptions;

/**
 * tlw0_emit_program:
 * @prog: a program that passed tlw0_program_check()
 * @opts: emission options
 *
 * Renders the whole program as one C translation unit.
 *
 * Returns: (transfer full): the C source
 */
gchar *
tlw0_emit_program(
	Tlw0Program            *prog,
	const Tlw0EmitOptions  *opts
);

G_END_DECLS

#endif /* TLW0_EMIT_H */
