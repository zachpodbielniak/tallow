/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-compat.h - the libc calls macOS lacks, for the runtime's own sources.
 *
 * Private and never installed. Each stand-in keeps the guarantee of the
 * call it replaces: getrandom() is the kernel's generator (getentropy(2)),
 * explicit_bzero() a wipe the compiler may not remove (memset_s()).
 * Include it before any other header.  A host that already defines one of
 * them (a build with its own such header) keeps its own.
 */

#ifndef TLW_COMPAT_H
#define TLW_COMPAT_H

#ifdef __APPLE__

/* memset_s() is declared only when this is set before <string.h> */
#ifndef __STDC_WANT_LIB_EXT1__
#define __STDC_WANT_LIB_EXT1__ 1
#endif

#include <string.h>
#include <sys/random.h>
#include <sys/types.h>

/* getentropy() refuses more than 256 bytes at once; like getrandom() this
 * may return fewer bytes than asked for */
static __inline__ ssize_t
tlw_compat_getrandom(
	void           *buf,
	size_t          len,
	unsigned int    flags
){
	size_t piece;

	(void)flags;
	piece = len < 256 ? len : 256;
	return getentropy(buf, piece) == 0 ? (ssize_t)piece : -1;
}
#ifndef getrandom
#define getrandom(buf, len, flags) tlw_compat_getrandom((buf), (len), (flags))
#endif
#ifndef explicit_bzero
#define explicit_bzero(buf, len) ((void)memset_s((buf), (len), 0, (len)))
#endif

#endif /* __APPLE__ */

#endif /* TLW_COMPAT_H */
