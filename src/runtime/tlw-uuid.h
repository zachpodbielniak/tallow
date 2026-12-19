/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-uuid.h - the C side of Tallow's built-in `uuid` (tallow 0.39).
 *
 * A uuid is 16 bytes held by value as one unsigned 128-bit integer, the
 * first byte the most significant. So `==` is one comparison and `<` is
 * the unsigned byte order of RFC 9562 section 6.11, and it goes into
 * structs, arrays and optionals like any other number. The bits are read
 * and made in std/tallow/uuid.tlw; here are the two halves, the text, the
 * name-based hashes, and the generators, which need a clock, the kernel's
 * random numbers and one state per process.
 *
 * The functions ending in _s are the same for suet, whose values have no
 * 128-bit integer: a uuid there is its text, which orders the same way.
 */

#if !defined(TALLOW_RT_INSIDE) && !defined(TALLOW_RT_COMPILATION)
#error "Only <tallow-rt.h> can be included directly."
#endif

#ifndef TLW_UUID_H
#define TLW_UUID_H

#include <glib.h>
#include "tlw-types.h"

G_BEGIN_DECLS

#ifndef __GI_SCANNER__

/* the two halves, most significant first, as one value and back */
static inline TlwUuid
tlw_uuid_from_u64s(
	guint64         hi,
	guint64         lo
){
	return ((TlwUuid)hi << 64) | lo;
}

static inline guint64
tlw_uuid_hi(
	TlwUuid         u
){
	return (guint64)(u >> 64);
}

static inline guint64
tlw_uuid_lo(
	TlwUuid         u
){
	return (guint64)u;
}

/* the 36 characters of RFC 9562 section 4, lower case (transfer full) */
gchar *
tlw_uuid_to_str(
	TlwUuid         u
);

/*
 * a name-based uuid (RFC 9562 sections 5.3 and 5.5): the hash of the
 * namespace's 16 bytes and the name's; @version 3 is MD5, 5 is SHA-1
 */
TlwUuid
tlw_uuid_from_name(
	TlwUuid         ns,
	const gchar    *name,
	gint64          version
);

/* random (version 4): 122 bits of getrandom(2) */
TlwUuid
tlw_uuid_random(
	void
);

/*
 * by time: @version 7 (milliseconds, a 12-bit counter, 62 random bits), or
 * 1 and 6 (100 ns ticks, a random clock sequence and node). Each is
 * greater than the last one of its version this process made, also within
 * one tick and when the clock steps back (section 6.2).
 */
TlwUuid
tlw_uuid_by_time(
	gint64          version
);

#endif /* __GI_SCANNER__ */

/* the same on text, for suet (transfer full); see the top of this file */
gchar  *tlw_uuid_from_u64s_s (guint64 hi, guint64 lo);
guint64 tlw_uuid_hi_s        (const gchar *u);
guint64 tlw_uuid_lo_s        (const gchar *u);
gchar  *tlw_uuid_to_str_s    (const gchar *u);
gchar  *tlw_uuid_from_name_s (const gchar *ns, const gchar *name, gint64 version);
gchar  *tlw_uuid_random_s    (void);
gchar  *tlw_uuid_by_time_s   (gint64 version);

G_END_DECLS

#endif /* TLW_UUID_H */
