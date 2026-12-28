/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-uuid.c - the `uuid` type: RFC 9562 text, byte order, map keys and
 * the version 7 generator (section 6.2, Method 2).
 */

#include "tlw-compat.h"
#include "tallow-rt.h"

#include <errno.h>
#include <pthread.h>
#include <string.h>
#include <sys/random.h>

#define UUID_TEXT_LEN 36
#define RAND_B_LIMIT (G_GUINT64_CONSTANT(1) << 62)
#define RAND_A_LIMIT 0x1000
#define UNIX_TS_MS_LIMIT (G_GINT64_CONSTANT(1) << 48)

G_DEFINE_QUARK(tallow-uuid-error-quark, tlw_uuid_error)

TlwOptUuid
tlw_opt_uuid_some(
	TlwUuid    v
){
	TlwOptUuid o;

	o.has = TRUE;
	o.val = v;
	return o;
}

TlwOptUuid
tlw_opt_uuid_none(
	void
){
	TlwOptUuid o;

	memset(&o, 0, sizeof o);
	return o;
}

TlwUuid *
tlw_uuid_copy(
	const TlwUuid    *u
){
	TlwUuid *copy;

	copy = g_new(TlwUuid, 1);
	*copy = *u;
	return copy;
}

void
tlw_uuid_free(
	TlwUuid    *u
){
	g_free(u);
}

G_DEFINE_BOXED_TYPE(TlwUuid, tlw_uuid, tlw_uuid_copy, tlw_uuid_free)

static gboolean
is_hyphen_offset(
	gsize    offset
){
	return offset == 8 || offset == 13 || offset == 18 || offset == 23;
}

/* a byte as a parse message shows it: quoted, and \xhh unless printable */
static gchar *
shown_byte(
	guchar    b
){
	if (b >= 0x20 && b < 0x7f)
		return g_strdup_printf("'%c'", b);
	return g_strdup_printf("'\\x%02x'", b);
}

gboolean
tlw_uuid_parse(
	const gchar    *text,
	TlwUuid        *out_result,
	GError        **error
){
	TlwUuid u;
	gsize len;
	gsize i;
	guint n;

	len = strlen(text);
	if (len != UUID_TEXT_LEN) {
		g_set_error(error, TLW_UUID_ERROR, TLW_UUID_ERROR_LENGTH,
			"uuid: 36 bytes expected, got %" G_GSIZE_FORMAT, len);
		return FALSE;
	}
	memset(&u, 0, sizeof u);
	n = 0;
	for (i = 0; i < UUID_TEXT_LEN; i++) {
		guchar c = (guchar)text[i];
		g_autofree gchar *shown = NULL;

		if (is_hyphen_offset(i)) {
			if (c == '-')
				continue;
			shown = shown_byte(c);
			g_set_error(error, TLW_UUID_ERROR, TLW_UUID_ERROR_HYPHEN,
				"uuid: '-' expected at offset %" G_GSIZE_FORMAT ", found %s", i, shown);
			return FALSE;
		}
		if (c == '-') {
			g_set_error(error, TLW_UUID_ERROR, TLW_UUID_ERROR_HYPHEN,
				"uuid: '-' at offset %" G_GSIZE_FORMAT ", where a hex digit belongs "
				"(hyphens go at offsets 8, 13, 18, 23)", i);
			return FALSE;
		}
		if (!g_ascii_isxdigit(c)) {
			shown = shown_byte(c);
			g_set_error(error, TLW_UUID_ERROR, TLW_UUID_ERROR_DIGIT,
				"uuid: hex digit expected at offset %" G_GSIZE_FORMAT ", found %s", i, shown);
			return FALSE;
		}
		u.bytes[n / 2] = (guint8)((u.bytes[n / 2] << 4) | g_ascii_xdigit_value(c));
		n++;
	}
	*out_result = u;
	return TRUE;
}

TlwUuid
tlw_uuid_literal(
	const gchar    *text
){
	g_autoptr(GError) error = NULL;
	TlwUuid u;

	if (!tlw_uuid_parse(text, &u, &error))
		tlw_panic(error->message);
	return u;
}

gchar *
tlw_uuid_to_str(
	TlwUuid    u
){
	static const gchar digits[] = "0123456789abcdef";
	gchar *text;
	gsize at;
	guint i;

	text = g_malloc(UUID_TEXT_LEN + 1);
	at = 0;
	for (i = 0; i < 16; i++) {
		if (is_hyphen_offset(at))
			text[at++] = '-';
		text[at++] = digits[u.bytes[i] >> 4];
		text[at++] = digits[u.bytes[i] & 0x0f];
	}
	text[at] = '\0';
	return text;
}

gint
tlw_uuid_cmp(
	TlwUuid    a,
	TlwUuid    b
){
	return memcmp(a.bytes, b.bytes, sizeof a.bytes);
}

gboolean
tlw_uuid_eq(
	TlwUuid    a,
	TlwUuid    b
){
	return memcmp(a.bytes, b.bytes, sizeof a.bytes) == 0;
}

guint
tlw_uuid_hash(
	gconstpointer    key
){
	const TlwUuid *u = key;
	guint32 h;
	guint i;

	/* FNV-1a over the 16 bytes */
	h = 2166136261u;
	for (i = 0; i < 16; i++) {
		h ^= u->bytes[i];
		h *= 16777619u;
	}
	return h;
}

gboolean
tlw_uuid_equal(
	gconstpointer    a,
	gconstpointer    b
){
	return tlw_uuid_eq(*(const TlwUuid *)a, *(const TlwUuid *)b);
}

TlwUuid *
tlw_uuid_box(
	TlwUuid    u
){
	return tlw_uuid_copy(&u);
}

TlwUuid
tlw_uuid_nil(
	void
){
	TlwUuid nil;

	memset(&nil, 0, sizeof nil);
	return nil;
}

GHashTable *
tlw_uuid_map_new(
	GDestroyNotify    value_free
){
	return g_hash_table_new_full(tlw_uuid_hash, tlw_uuid_equal, (GDestroyNotify)tlw_uuid_free, value_free);
}

static gint
compare_uuid_keys(
	gconstpointer    a,
	gconstpointer    b
){
	return memcmp(((const TlwUuid *)a)->bytes, ((const TlwUuid *)b)->bytes, 16);
}

GArray *
tlw_map_uuid_keys_sorted(
	GHashTable    *map
){
	GArray *keys;
	GHashTableIter it;
	gpointer k;

	keys = g_array_sized_new(FALSE, FALSE, sizeof(TlwUuid), g_hash_table_size(map));
	g_hash_table_iter_init(&it, map);
	while (g_hash_table_iter_next(&it, &k, NULL))
		g_array_append_val(keys, *(TlwUuid *)k);
	g_array_sort(keys, compare_uuid_keys);
	return keys;
}

gint64
tlw_uuid_version(
	TlwUuid    u
){
	return u.bytes[6] >> 4;
}

gint64
tlw_uuid_variant(
	TlwUuid    u
){
	guint8 top = u.bytes[8];

	if ((top & 0x80) == 0)
		return 0;
	if ((top & 0xc0) == 0x80)
		return 2;
	if ((top & 0xe0) == 0xc0)
		return 6;
	return 7;
}

GArray *
tlw_uuid_bytes(
	TlwUuid    u
){
	GArray *a;

	a = g_array_sized_new(FALSE, FALSE, sizeof(guint8), sizeof u.bytes);
	g_array_append_vals(a, u.bytes, sizeof u.bytes);
	return a;
}

static guint64
big_endian(
	const guint8    *bytes,
	guint            len
){
	guint64 v;
	guint i;

	v = 0;
	for (i = 0; i < len; i++)
		v = (v << 8) | bytes[i];
	return v;
}

TlwOptI64
tlw_uuid_unix_ts_ms(
	TlwUuid    u
){
	if (tlw_uuid_version(u) != 7 || tlw_uuid_variant(u) != 2)
		return tlw_opt_i64_none();
	return tlw_opt_i64_some((gint64)big_endian(u.bytes, 6));
}

static void
put_unix_ts_ms(
	TlwUuid    *u,
	gint64      unix_ts_ms
){
	guint i;

	for (i = 0; i < 6; i++)
		u->bytes[i] = (guint8)(unix_ts_ms >> (40 - 8 * i));
}

static void
set_version_7_and_variant(
	TlwUuid    *u
){
	u->bytes[6] = (guint8)((u->bytes[6] & 0x0f) | 0x70);
	u->bytes[8] = (guint8)((u->bytes[8] & 0x3f) | 0x80);
}

TlwUuid
tlw_uuid_v7_from(
	gint64     unix_ts_ms,
	GArray    *rand
){
	/* on the stack: a panic handler may leave with a longjmp() */
	gchar message[128];
	guint got;
	TlwUuid u;

	if (unix_ts_ms < 0 || unix_ts_ms >= UNIX_TS_MS_LIMIT) {
		g_snprintf(message, sizeof message,
			"uuid_v7_from: unix_ts_ms %" G_GINT64_FORMAT " is outside 0 to 2^48 - 1",
			unix_ts_ms);
		tlw_panic(message);
	}
	if (rand && g_array_get_element_size(rand) != 1) {
		g_snprintf(message, sizeof message,
			"uuid_v7_from: an array of bytes expected, its elements are %u bytes",
			g_array_get_element_size(rand));
		tlw_panic(message);
	}
	got = rand ? rand->len : 0;
	if (got != TLW_UUID_V7_RAND_BYTES) {
		g_snprintf(message, sizeof message,
			"uuid_v7_from: %d random bytes expected, got %u", TLW_UUID_V7_RAND_BYTES, got);
		tlw_panic(message);
	}
	put_unix_ts_ms(&u, unix_ts_ms);
	memcpy(u.bytes + 6, rand->data, TLW_UUID_V7_RAND_BYTES);
	set_version_7_and_variant(&u);
	return u;
}

/* a fresh counter from random bytes 0 to 9, its top bit 0 */
static void
start_counter(
	TlwUuidV7State    *state,
	gint64             unix_ts_ms,
	const guint8      *random
){
	state->unix_ts_ms = unix_ts_ms;
	state->rand_a = (guint16)(big_endian(random, 2) & 0x7ff);
	state->rand_b = big_endian(random + 2, 8) & (RAND_B_LIMIT - 1);
	state->seeded = TRUE;
}

/* the counter plus 1 to 2^32 from random bytes 10 to 13; FALSE when the
 * sum does not fit in 74 bits */
static gboolean
step_counter(
	TlwUuidV7State    *state,
	const guint8      *random
){
	state->rand_b += 1 + big_endian(random + 10, 4);
	if (state->rand_b >= RAND_B_LIMIT) {
		state->rand_b -= RAND_B_LIMIT;
		state->rand_a++;
	}
	return state->rand_a < RAND_A_LIMIT;
}

TlwUuid
tlw_uuid_v7_next(
	TlwUuidV7State    *state,
	gint64             now_ms,
	const guint8      *random
){
	TlwUuid u;
	guint i;

	if (!state->seeded || now_ms > state->unix_ts_ms)
		start_counter(state, now_ms, random);
	else if (!step_counter(state, random)) {
		if (state->unix_ts_ms + 1 >= UNIX_TS_MS_LIMIT)
			tlw_panic("uuid_v7: the counter is full at the last millisecond, 2^48 - 1");
		start_counter(state, state->unix_ts_ms + 1, random);
	}
	put_unix_ts_ms(&u, state->unix_ts_ms);
	u.bytes[6] = (guint8)(state->rand_a >> 8);
	u.bytes[7] = (guint8)state->rand_a;
	for (i = 0; i < 8; i++)
		u.bytes[8 + i] = (guint8)(state->rand_b >> (56 - 8 * i));
	set_version_7_and_variant(&u);
	return u;
}

static void
fill_random(
	guint8    *buf,
	gsize      len
){
	gsize have;

	have = 0;
	while (have < len) {
		ssize_t got = getrandom(buf + have, len - have, 0);

		if (got < 0) {
			g_autofree gchar *message = NULL;

			if (errno == EINTR)
				continue;
			message = g_strdup_printf("uuid_v7: getrandom: %s", g_strerror(errno));
			tlw_panic(message);
		}
		have += (gsize)got;
	}
}

/* the process's generator: one lock over the state, held across fork so a
 * child never inherits it half-written, and the child's counter cleared so
 * it never continues its parent's sequence */
static struct {
	pthread_mutex_t    lock;
	TlwUuidV7State     state;
} v7_generator = { PTHREAD_MUTEX_INITIALIZER, { 0, 0, 0, FALSE } };

static pthread_once_t v7_fork_handlers_once = PTHREAD_ONCE_INIT;

static void
lock_v7_generator_before_fork(
	void
){
	pthread_mutex_lock(&v7_generator.lock);
}

static void
unlock_v7_generator_in_parent(
	void
){
	pthread_mutex_unlock(&v7_generator.lock);
}

static void
clear_v7_generator_in_child(
	void
){
	memset(&v7_generator.state, 0, sizeof v7_generator.state);
	pthread_mutex_unlock(&v7_generator.lock);
}

static void
install_v7_fork_handlers(
	void
){
	int failed = pthread_atfork(lock_v7_generator_before_fork,
		unlock_v7_generator_in_parent, clear_v7_generator_in_child);

	if (failed) {
		g_autofree gchar *message = g_strdup_printf(
			"uuid_v7: pthread_atfork: %s", g_strerror(failed));

		tlw_panic(message);
	}
}

TlwUuid
tlw_uuid_v7(
	void
){
	guint8 random[TLW_UUID_V7_RANDOM_BYTES];
	TlwUuid u;

	pthread_once(&v7_fork_handlers_once, install_v7_fork_handlers);
	fill_random(random, sizeof random);
	pthread_mutex_lock(&v7_generator.lock);
	u = tlw_uuid_v7_next(&v7_generator.state, g_get_real_time() / 1000, random);
	pthread_mutex_unlock(&v7_generator.lock);
	return u;
}
