/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-uuid.h - the `uuid` type: a 16-byte RFC 9562 UUID held by value.
 *
 * Text is the canonical form of RFC 9562 section 4: 36 characters, 32 hex
 * digits in groups of 8-4-4-4-12 joined by hyphens. Either case is read;
 * lower case is written. Values compare and order by their bytes as
 * unsigned numbers, which is also the order of their canonical text.
 *
 * Version 7 (time-ordered) UUIDs are made by tlw_uuid_v7(): a 48-bit Unix
 * timestamp in milliseconds, then 74 bits that are random at each new
 * millisecond and grow by a random step within one (RFC 9562 section 6.2,
 * Method 2), so the UUIDs one process makes are strictly increasing.
 */

#if !defined(TALLOW_RT_INSIDE) && !defined(TALLOW_RT_COMPILATION)
#error "Only <tallow-rt.h> can be included directly."
#endif

#ifndef TLW_UUID_H
#define TLW_UUID_H

#include <glib.h>
#include <glib-object.h>

#include "tlw-types.h"

G_BEGIN_DECLS

/**
 * TlwUuid:
 * @bytes: the 16 bytes, most significant first
 *
 * A UUID, passed and stored by value.
 */
typedef struct {
	guint8 bytes[16];
} TlwUuid;

/**
 * TlwOptUuid:
 * @has: whether a value is present
 * @val: the value when @has
 *
 * `?uuid`.
 */
typedef struct {
	gboolean has;
	TlwUuid val;
} TlwOptUuid;

/**
 * tlw_opt_uuid_some: (skip)
 * @v: a UUID
 *
 * Returns: a `?uuid` holding @v
 */
TlwOptUuid
tlw_opt_uuid_some(
	TlwUuid    v
);

/**
 * tlw_opt_uuid_none: (skip)
 *
 * Returns: an empty `?uuid`
 */
TlwOptUuid
tlw_opt_uuid_none(
	void
);

#define TLW_TYPE_UUID (tlw_uuid_get_type())

/**
 * tlw_uuid_get_type:
 *
 * Returns: the boxed #GType of #TlwUuid
 */
GType tlw_uuid_get_type(void) G_GNUC_CONST;

/**
 * tlw_uuid_copy:
 * @u: a UUID
 *
 * Returns: (transfer full): a copy of @u on the heap
 */
TlwUuid *tlw_uuid_copy(const TlwUuid *u);

/**
 * tlw_uuid_free:
 * @u: (transfer full) (nullable): a UUID from tlw_uuid_copy()
 */
void tlw_uuid_free(TlwUuid *u);

/**
 * TLW_UUID_ERROR:
 *
 * The error domain of tlw_uuid_parse().
 */
#define TLW_UUID_ERROR (tlw_uuid_error_quark())

/**
 * TlwUuidError:
 * @TLW_UUID_ERROR_LENGTH: the text is not 36 bytes long
 * @TLW_UUID_ERROR_HYPHEN: a hyphen is missing at offset 8, 13, 18 or 23,
 *   or stands anywhere else
 * @TLW_UUID_ERROR_DIGIT: a byte that should be a hex digit is not one
 *
 * Why a text is not a UUID.
 */
typedef enum {
	TLW_UUID_ERROR_LENGTH,
	TLW_UUID_ERROR_HYPHEN,
	TLW_UUID_ERROR_DIGIT
} TlwUuidError;

GQuark tlw_uuid_error_quark(void);

/**
 * tlw_uuid_parse:
 * @text: the canonical text of a UUID, in either case
 * @out_result: (out caller-allocates): the UUID
 * @error: return location for a #GError in #TLW_UUID_ERROR
 *
 * Reads @text strictly: exactly 36 bytes, hyphens at offsets 8, 13, 18
 * and 23, hex digits everywhere else. The message of an error names the
 * offset and the byte found there; a byte that is not printable ASCII is
 * written as \xHH.
 *
 * Returns: %TRUE when @text is a UUID
 */
gboolean
tlw_uuid_parse(
	const gchar    *text,
	TlwUuid        *out_result,
	GError        **error
);

/**
 * tlw_uuid_literal:
 * @text: canonical text already known to be a UUID
 *
 * The UUID of text known to be one, such as a `uuid` on suet, which
 * holds the text of a checked literal or of a formatted UUID. (On C a
 * `uuid"..."` literal is its 16 bytes, read at compile time.) Panics if
 * @text is not a UUID.
 *
 * Returns: the UUID
 */
TlwUuid
tlw_uuid_literal(
	const gchar    *text
);

/**
 * tlw_uuid_to_str:
 * @u: a UUID
 *
 * Returns: (transfer full): the canonical text of @u in lower case
 */
gchar *
tlw_uuid_to_str(
	TlwUuid    u
);

/**
 * tlw_uuid_cmp:
 * @a: a UUID
 * @b: a UUID
 *
 * Returns: negative, 0 or positive as @a orders before, equal to or after
 *   @b, comparing the bytes as unsigned numbers
 */
gint
tlw_uuid_cmp(
	TlwUuid    a,
	TlwUuid    b
);

/**
 * tlw_uuid_eq:
 * @a: a UUID
 * @b: a UUID
 *
 * Returns: whether @a and @b have the same bytes
 */
gboolean
tlw_uuid_eq(
	TlwUuid    a,
	TlwUuid    b
);

/**
 * tlw_uuid_hash:
 * @key: (type TlwUuid): a pointer to a UUID
 *
 * A #GHashFunc for UUID keys.
 *
 * Returns: the hash of the UUID
 */
guint
tlw_uuid_hash(
	gconstpointer    key
);

/**
 * tlw_uuid_equal:
 * @a: (type TlwUuid): a pointer to a UUID
 * @b: (type TlwUuid): a pointer to a UUID
 *
 * A #GEqualFunc for UUID keys.
 *
 * Returns: whether the two UUIDs are equal
 */
gboolean
tlw_uuid_equal(
	gconstpointer    a,
	gconstpointer    b
);

/**
 * tlw_uuid_box:
 * @u: a UUID
 *
 * Returns: (transfer full): @u copied to the heap, as a map key
 */
TlwUuid *
tlw_uuid_box(
	TlwUuid    u
);

/**
 * tlw_uuid_nil:
 *
 * Returns: the nil UUID (RFC 9562 section 5.9), all 128 bits zero; the
 *   value of a `uuid` that has not been given one
 */
TlwUuid
tlw_uuid_nil(
	void
);

/**
 * tlw_uuid_map_new:
 * @value_free: (nullable): frees a value, or %NULL
 *
 * A `{uuid: V}` map: the keys are #TlwUuid boxes (tlw_uuid_box()), owned
 * by the map.
 *
 * Returns: (transfer full) (element-type TlwUuid gpointer): a new, empty map
 */
GHashTable *
tlw_uuid_map_new(
	GDestroyNotify    value_free
);

/**
 * tlw_map_uuid_keys_sorted:
 * @map: (element-type TlwUuid gpointer): a map made by tlw_uuid_map_new()
 *
 * Returns: (transfer full) (element-type TlwUuid): the keys of @map, in
 *   ascending byte order
 */
GArray *
tlw_map_uuid_keys_sorted(
	GHashTable    *map
);

/**
 * tlw_uuid_version:
 * @u: a UUID
 *
 * Returns: the version field, the high 4 bits of byte 6 (7 for a v7 UUID)
 */
gint64
tlw_uuid_version(
	TlwUuid    u
);

/**
 * tlw_uuid_variant:
 * @u: a UUID
 *
 * The variant field of RFC 9562 section 4.1, as its significant bits read
 * as a number: 0 (0b0xx, NCS, the Nil UUID), 2 (0b10x, RFC 9562),
 * 6 (0b110, Microsoft) or 7 (0b111, reserved, the Max UUID).
 *
 * Returns: 0, 2, 6 or 7
 */
gint64
tlw_uuid_variant(
	TlwUuid    u
);

/**
 * tlw_uuid_bytes:
 * @u: a UUID
 *
 * Returns: (transfer full) (element-type guint8): the 16 bytes of @u
 */
GArray *
tlw_uuid_bytes(
	TlwUuid    u
);

/**
 * tlw_uuid_unix_ts_ms: (skip)
 * @u: a UUID
 *
 * Returns: the 48-bit Unix timestamp in milliseconds of a version 7 UUID of
 *   the RFC 9562 variant; none for any other UUID
 */
TlwOptI64
tlw_uuid_unix_ts_ms(
	TlwUuid    u
);

/**
 * TLW_UUID_V7_RAND_BYTES:
 *
 * How many bytes tlw_uuid_v7_from() takes: the 74 bits of rand_a and
 * rand_b fill bytes 6 to 15, around the version and variant bits.
 */
#define TLW_UUID_V7_RAND_BYTES 10

/**
 * tlw_uuid_v7_from:
 * @unix_ts_ms: milliseconds since the Unix epoch, 0 to 2^48 - 1
 * @rand: (element-type guint8): TLW_UUID_V7_RAND_BYTES bytes
 *
 * A version 7 UUID from given parts, deterministically: @unix_ts_ms
 * big-endian in bytes 0 to 5, @rand in bytes 6 to 15, then the version
 * (the high 4 bits of byte 6) set to 7 and the variant (the high 2 bits
 * of byte 8) to 0b10. Panics when @unix_ts_ms is out of range, or @rand
 * is not an array of bytes or does not hold TLW_UUID_V7_RAND_BYTES of them.
 *
 * Returns: the UUID
 */
TlwUuid
tlw_uuid_v7_from(
	gint64     unix_ts_ms,
	GArray    *rand
);

/**
 * TlwUuidV7State:
 * @unix_ts_ms: the timestamp of the last UUID made
 * @rand_a: its 12-bit rand_a
 * @rand_b: its 62-bit rand_b
 * @seeded: whether a UUID was made since the state was cleared
 *
 * What tlw_uuid_v7_next() keeps between calls: rand_a and rand_b are one
 * 74-bit counter, rand_a its high bits.
 */
typedef struct {
	gint64      unix_ts_ms;
	guint16     rand_a;
	guint64     rand_b;
	gboolean    seeded;
} TlwUuidV7State;

/**
 * TLW_UUID_V7_RANDOM_BYTES:
 *
 * How many random bytes one tlw_uuid_v7_next() step takes: 10 for a new
 * counter, 4 for a step within a millisecond.
 */
#define TLW_UUID_V7_RANDOM_BYTES 14

/**
 * tlw_uuid_v7_next: (skip)
 * @state: the generator's state
 * @now_ms: the clock, in milliseconds since the Unix epoch
 * @random: TLW_UUID_V7_RANDOM_BYTES random bytes
 *
 * One step of RFC 9562 section 6.2, Method 2 (monotonic random). When
 * @now_ms is past the last timestamp the counter starts afresh from
 * @random, its top bit 0 so it has room to grow; otherwise (the same
 * millisecond, or a clock that went back) the timestamp stays and the
 * counter grows by a random step from 1 to 2^32. A counter that would
 * pass 74 bits moves the timestamp one millisecond ahead and starts
 * afresh; at the last millisecond, 2^48 - 1, there is none ahead, and it
 * panics rather than wrap to 0. Every result orders strictly after the one
 * before.
 *
 * Returns: the next UUID
 */
TlwUuid
tlw_uuid_v7_next(
	TlwUuidV7State    *state,
	gint64             now_ms,
	const guint8      *random
);

/**
 * tlw_uuid_v7:
 *
 * A new version 7 UUID from the real-time clock and getrandom(2). One
 * process makes strictly increasing UUIDs, across threads; a forked child
 * starts a counter of its own, so it never repeats its parent's sequence.
 *
 * Returns: the UUID
 */
TlwUuid
tlw_uuid_v7(
	void
);

G_END_DECLS

#endif /* TLW_UUID_H */
