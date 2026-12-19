/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-uuid.c - text, hashes and generators of uuids (RFC 9562).
 */

#ifndef TALLOW_RT_COMPILATION
#define TALLOW_RT_COMPILATION
#endif

#include <errno.h>
#include <string.h>
#include <sys/random.h>
#include "tallow-rt.h"

/* 100 ns ticks from the Gregorian epoch (1582-10-15) to the Unix epoch */
#define GREGORIAN_TICKS (G_GUINT64_CONSTANT(0x01B21DD213814000))

/* the last time-based uuid of each kind this process made */
static GMutex state_lock;
static guint64 last_ms;
static guint last_counter;
static guint64 last_ticks[2];
static guint64 node_and_seq[2];

/* set the version and variant bits (sections 4.1 and 4.2) */
static TlwUuid
stamped(
	guint64     hi,
	guint64     lo,
	guint       version
){
	hi = (hi & ~G_GUINT64_CONSTANT(0xF000)) | ((guint64)version << 12);
	lo = (lo & G_GUINT64_CONSTANT(0x3FFFFFFFFFFFFFFF)) | G_GUINT64_CONSTANT(0x8000000000000000);
	return tlw_uuid_from_u64s(hi, lo);
}

/* fill from the kernel's CSPRNG; there is no fallback to a weaker source */
static void
random_bytes(
	gpointer    buf,
	gsize       n
){
	guint8 *p = buf;

	while (n > 0) {
		gssize got = getrandom(p, n, 0);

		if (got < 0 && errno == EINTR)
			continue;
		if (got <= 0)
			tlw_panic("uuid: the system has no random numbers (getrandom failed)");
		p += got;
		n -= (gsize)got;
	}
}

gchar *
tlw_uuid_to_str(
	TlwUuid     u
){
	guint64 hi = tlw_uuid_hi(u);
	guint64 lo = tlw_uuid_lo(u);

	return g_strdup_printf("%08x-%04x-%04x-%04x-%012" G_GINT64_MODIFIER "x", (guint)(hi >> 32),
	                       (guint)(hi >> 16) & 0xFFFF, (guint)hi & 0xFFFF, (guint)(lo >> 48),
	                       lo & G_GUINT64_CONSTANT(0xFFFFFFFFFFFF));
}

TlwUuid
tlw_uuid_from_name(
	TlwUuid         ns,
	const gchar    *name,
	gint64          version
){
	GChecksum *sum;
	guint8 digest[32];
	guint64 half[2];
	gsize n = sizeof(digest);

	half[0] = GUINT64_TO_BE(tlw_uuid_hi(ns));
	half[1] = GUINT64_TO_BE(tlw_uuid_lo(ns));
	sum = g_checksum_new(version == 3 ? G_CHECKSUM_MD5 : G_CHECKSUM_SHA1);
	g_checksum_update(sum, (const guchar *)half, sizeof(half));
	g_checksum_update(sum, (const guchar *)name, (gssize)strlen(name));
	g_checksum_get_digest(sum, digest, &n);
	g_checksum_free(sum);
	memcpy(half, digest, sizeof(half));
	return stamped(GUINT64_FROM_BE(half[0]), GUINT64_FROM_BE(half[1]), (guint)version);
}

TlwUuid
tlw_uuid_random(
	void
){
	guint64 half[2];

	random_bytes(half, sizeof(half));
	return stamped(half[0], half[1], 4);
}

/*
 * Version 7: 48 bits of milliseconds, a 12-bit counter, 62 random bits
 * (section 6.2, method 1). The counter starts each millisecond at a random
 * value below 2048, so there is room to count; when it runs out, or the
 * clock has stepped back, time goes on from the last value used.
 */
static TlwUuid
next_v7(
	void
){
	guint64 now = (guint64)(g_get_real_time() / 1000);
	guint64 rnd[2];

	random_bytes(rnd, sizeof(rnd));
	g_mutex_lock(&state_lock);
	if (now > last_ms) {
		last_ms = now;
		last_counter = (guint)(rnd[0] & 0x7FF);
	} else if (++last_counter > 0xFFF) {
		last_ms++;
		last_counter = (guint)(rnd[0] & 0x7FF);
	}
	now = (last_ms << 16) | last_counter;
	g_mutex_unlock(&state_lock);
	return stamped(now, rnd[1], 7);
}

/*
 * Versions 1 and 6: the same 60-bit tick count in two orders, a clock
 * sequence and a node. The node is random with its multicast bit set, so
 * it is no machine's address (section 6.10); both are drawn once.
 */
static TlwUuid
next_gregorian(
	guint       version
){
	guint which = version == 6 ? 1 : 0;
	guint64 now = (guint64)g_get_real_time() * 10 + GREGORIAN_TICKS;
	guint64 tail;

	g_mutex_lock(&state_lock);
	if (node_and_seq[which] == 0) {
		random_bytes(&node_and_seq[which], sizeof(guint64));
		node_and_seq[which] |= G_GUINT64_CONSTANT(0x010000000000);
	}
	if (now <= last_ticks[which])
		now = last_ticks[which] + 1;
	last_ticks[which] = now;
	tail = node_and_seq[which];
	g_mutex_unlock(&state_lock);
	if (version == 6)
		return stamped(((now >> 12) << 16) | (now & 0xFFF), tail, 6);
	return stamped((now << 32) | ((now >> 16) & G_GUINT64_CONSTANT(0xFFFF0000)) | (now >> 48), tail, 1);
}

TlwUuid
tlw_uuid_by_time(
	gint64      version
){
	return version == 7 ? next_v7() : next_gregorian((guint)version);
}

/* ---- on text, for suet ---- */

/* the value of a canonical text (suet only holds those) */
static TlwUuid
from_text(
	const gchar    *s
){
	TlwUuid u = 0;

	for (; *s != '\0'; s++) {
		if (*s != '-')
			u = (u << 4) | (guint)g_ascii_xdigit_value(*s);
	}
	return u;
}

gchar *
tlw_uuid_from_u64s_s(
	guint64     hi,
	guint64     lo
){
	return tlw_uuid_to_str(tlw_uuid_from_u64s(hi, lo));
}

guint64
tlw_uuid_hi_s(
	const gchar    *u
){
	return tlw_uuid_hi(from_text(u));
}

guint64
tlw_uuid_lo_s(
	const gchar    *u
){
	return tlw_uuid_lo(from_text(u));
}

gchar *
tlw_uuid_to_str_s(
	const gchar    *u
){
	return g_strdup(u);
}

gchar *
tlw_uuid_from_name_s(
	const gchar    *ns,
	const gchar    *name,
	gint64          version
){
	return tlw_uuid_to_str(tlw_uuid_from_name(from_text(ns), name, version));
}

gchar *
tlw_uuid_random_s(
	void
){
	return tlw_uuid_to_str(tlw_uuid_random());
}

gchar *
tlw_uuid_by_time_s(
	gint64      version
){
	return tlw_uuid_to_str(tlw_uuid_by_time(version));
}
