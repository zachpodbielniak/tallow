/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * test-uuid.c - the `uuid` type: the RFC 9562 test vectors, strict text
 * parsing with an error code for each fault, byte order, map keys, and the
 * version 7 generator (section 6.2, Method 2) across threads and fork.
 */

#include "tallow-rt.h"

#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

#define TWO_POW_62 (G_GUINT64_CONSTANT(1) << 62)
#define TWO_POW_48 (G_GINT64_CONSTANT(1) << 48)

static const gchar *const hyphen_offsets_text = "8, 13, 18, 23";

static gboolean
is_hyphen_offset(
	gint    offset
){
	return offset == 8 || offset == 13 || offset == 18 || offset == 23;
}

static TlwUuid
parsed(
	const gchar    *text
){
	g_autoptr(GError) error = NULL;
	TlwUuid u;

	memset(&u, 0, sizeof u);
	if (!tlw_uuid_parse(text, &u, &error))
		g_error("%s does not parse: %s", text, error->message);
	return u;
}

static GArray *
byte_array(
	const guint8    *bytes,
	guint            len
){
	GArray *a;

	a = g_array_sized_new(FALSE, FALSE, sizeof(guint8), len);
	g_array_append_vals(a, bytes, len);
	return a;
}

static TlwUuid
random_uuid(
	void
){
	TlwUuid u;
	guint i;

	for (i = 0; i < 16; i++)
		u.bytes[i] = (guint8)g_test_rand_int_range(0, 256);
	return u;
}

static gint
sign_of(
	gint    n
){
	return n < 0 ? -1 : n > 0 ? 1 : 0;
}

/* the counter of a v7 UUID: rand_a (12 bits) then rand_b (62 bits) */
static void
v7_counter(
	TlwUuid     u,
	guint16    *rand_a,
	guint64    *rand_b
){
	guint i;

	*rand_a = (guint16)(((u.bytes[6] & 0x0f) << 8) | u.bytes[7]);
	*rand_b = u.bytes[8] & 0x3f;
	for (i = 9; i < 16; i++)
		*rand_b = (*rand_b << 8) | u.bytes[i];
}

static gint64
v7_ms(
	TlwUuid    u
){
	gint64 ms;
	guint i;

	ms = 0;
	for (i = 0; i < 6; i++)
		ms = (ms << 8) | u.bytes[i];
	return ms;
}

/* RFC 9562 appendices A and B: every example UUID as the RFC prints it */
static const struct {
	const gchar    *section;
	const gchar    *text;
	gint64          version;
} rfc_vectors[] = {
	{ "A.1", "C232AB00-9414-11EC-B3C8-9F6BDECED846", 1 },
	{ "A.2", "5df41881-3aed-3515-88a7-2f4a814cf09e", 3 },
	{ "A.3", "919108f7-52d1-4320-9bac-f847db4148a8", 4 },
	{ "A.4", "2ed6657d-e927-568b-95e1-2665a8aea6a2", 5 },
	{ "A.5", "1EC9414C-232A-6B00-B3C8-9F6BDECED846", 6 },
	{ "A.6", "017F22E2-79B0-7CC3-98C4-DC0C0C07398F", 7 },
	{ "B.1", "2489E9AD-2EE2-8E00-8EC9-32D5F69181C0", 8 },
	{ "B.2", "5c146b14-3c52-8afd-938a-375d0df1fbf6", 8 },
};

static void
test_uuid_rfc_vectors_parse(
	void
){
	guint i;

	for (i = 0; i < G_N_ELEMENTS(rfc_vectors); i++) {
		g_autofree gchar *want = g_ascii_strdown(rfc_vectors[i].text, -1);
		g_autofree gchar *text = NULL;
		TlwUuid u;

		u = parsed(rfc_vectors[i].text);
		text = tlw_uuid_to_str(u);
		g_test_message("RFC 9562 %s: %s -> %s", rfc_vectors[i].section,
			rfc_vectors[i].text, text);
		g_assert_cmpstr(text, ==, want);
		g_assert_cmpint(tlw_uuid_version(u), ==, rfc_vectors[i].version);
		g_assert_cmpint(tlw_uuid_variant(u), ==, 2);
	}
}

#define A6_UNIX_TS_MS G_GINT64_CONSTANT(0x017F22E279B0)
#define A6_TEXT "017f22e2-79b0-7cc3-98c4-dc0c0c07398f"

static void
test_uuid_rfc_a6_from_fields(
	void
){
	/* section A.6: rand_a 0xCC3, rand_b 0b01 followed by 0x8C4DC0C0C07398F */
	const guint16 rand_a = 0xcc3;
	const guint64 rand_b = (G_GUINT64_CONSTANT(1) << 60) | G_GUINT64_CONSTANT(0x8C4DC0C0C07398F);
	guint8 rand[TLW_UUID_V7_RAND_BYTES];
	g_autoptr(GArray) rand_array = NULL;
	g_autofree gchar *text = NULL;
	TlwUuid u;
	guint i;

	g_assert_cmpint(A6_UNIX_TS_MS, ==, G_GINT64_CONSTANT(1645557742000));
	rand[0] = (guint8)(rand_a >> 8);
	rand[1] = (guint8)(rand_a & 0xff);
	for (i = 0; i < 8; i++)
		rand[2 + i] = (guint8)(rand_b >> (56 - 8 * i));
	rand_array = byte_array(rand, sizeof rand);
	u = tlw_uuid_v7_from(A6_UNIX_TS_MS, rand_array);
	text = tlw_uuid_to_str(u);
	g_test_message("A.6 from its fields: %s", text);
	g_assert_cmpstr(text, ==, A6_TEXT);
	g_assert_true(tlw_uuid_eq(u, parsed(A6_TEXT)));
}

static void
test_uuid_rfc_a6_from_octets(
	void
){
	/* bytes 6 to 15 of the A.6 UUID as given, then with the version and
	 * variant bits wrong: tlw_uuid_v7_from() sets them either way */
	static const guint8 as_given[TLW_UUID_V7_RAND_BYTES] = {
		0x7c, 0xc3, 0x98, 0xc4, 0xdc, 0x0c, 0x0c, 0x07, 0x39, 0x8f
	};
	static const guint8 bits_wrong[TLW_UUID_V7_RAND_BYTES] = {
		0xfc, 0xc3, 0x58, 0xc4, 0xdc, 0x0c, 0x0c, 0x07, 0x39, 0x8f
	};
	g_autoptr(GArray) a = byte_array(as_given, sizeof as_given);
	g_autoptr(GArray) b = byte_array(bits_wrong, sizeof bits_wrong);
	g_autofree gchar *text_a = NULL;
	g_autofree gchar *text_b = NULL;
	TlwOptI64 ms;

	text_a = tlw_uuid_to_str(tlw_uuid_v7_from(A6_UNIX_TS_MS, a));
	text_b = tlw_uuid_to_str(tlw_uuid_v7_from(A6_UNIX_TS_MS, b));
	g_assert_cmpstr(text_a, ==, A6_TEXT);
	g_assert_cmpstr(text_b, ==, A6_TEXT);
	ms = tlw_uuid_unix_ts_ms(parsed(A6_TEXT));
	g_assert_true(ms.has);
	g_assert_cmpint(ms.val, ==, A6_UNIX_TS_MS);
}

static void
test_uuid_v7_from_range(
	void
){
	static const guint8 zeros[TLW_UUID_V7_RAND_BYTES] = { 0 };
	g_autoptr(GArray) rand = byte_array(zeros, sizeof zeros);
	g_autofree gchar *lowest = NULL;
	g_autofree gchar *highest = NULL;

	lowest = tlw_uuid_to_str(tlw_uuid_v7_from(0, rand));
	highest = tlw_uuid_to_str(tlw_uuid_v7_from(TWO_POW_48 - 1, rand));
	g_assert_cmpstr(lowest, ==, "00000000-0000-7000-8000-000000000000");
	g_assert_cmpstr(highest, ==, "ffffffff-ffff-7000-8000-000000000000");
}

static void
test_uuid_v7_from_refuses(
	void
){
	static const guint8 zeros[TLW_UUID_V7_RAND_BYTES + 1] = { 0 };

	if (g_test_subprocess()) {
		const gchar *which = g_getenv("TLW_UUID_CASE");
		g_autoptr(GArray) rand = NULL;
		gint64 ms = 0;
		guint len = TLW_UUID_V7_RAND_BYTES;

		if (g_strcmp0(which, "negative") == 0)
			ms = -1;
		else if (g_strcmp0(which, "too-late") == 0)
			ms = TWO_POW_48;
		else if (g_strcmp0(which, "short") == 0)
			len = TLW_UUID_V7_RAND_BYTES - 1;
		else if (g_strcmp0(which, "long") == 0)
			len = TLW_UUID_V7_RAND_BYTES + 1;
		if (g_strcmp0(which, "wide") == 0) {
			static const guint32 words[TLW_UUID_V7_RAND_BYTES] = { 0 };

			rand = g_array_new(FALSE, FALSE, sizeof (guint32));
			g_array_append_vals(rand, words, G_N_ELEMENTS(words));
		} else {
			rand = byte_array(zeros, len);
		}
		(void)tlw_uuid_v7_from(ms, rand);
		return;
	}
	{
		static const gchar *const cases[] = { "negative", "too-late", "short", "long", "wide" };
		static const gchar *const said[] = {
			"*tallow: panic: uuid_v7_from: unix_ts_ms -1 is outside 0 to 2^48 - 1*",
			"*tallow: panic: uuid_v7_from: unix_ts_ms 281474976710656 is outside 0 to 2^48 - 1*",
			"*tallow: panic: uuid_v7_from: 10 random bytes expected, got 9*",
			"*tallow: panic: uuid_v7_from: 10 random bytes expected, got 11*",
			"*tallow: panic: uuid_v7_from: an array of bytes expected, its elements are 4 bytes*",
		};
		guint i;

		for (i = 0; i < G_N_ELEMENTS(cases); i++) {
			gchar **envp = g_environ_setenv(g_get_environ(), "TLW_UUID_CASE", cases[i], TRUE);

			g_test_trap_subprocess_with_envp(NULL, (const gchar * const *)envp, 0,
				G_TEST_SUBPROCESS_DEFAULT);
			g_strfreev(envp);
			g_test_message("TLW_UUID_CASE=%s", cases[i]);
			g_test_trap_assert_failed();
			g_test_trap_assert_stderr(said[i]);
		}
	}
}

static void
test_uuid_version_variant(
	void
){
	static const struct {
		const gchar    *text;
		gint64          version;
		gint64          variant;
	} cases[] = {
		{ "00000000-0000-0000-0000-000000000000", 0, 0 },
		{ "ffffffff-ffff-ffff-ffff-ffffffffffff", 15, 7 },
		{ "00000000-0000-7000-7fff-000000000000", 7, 0 },
		{ "00000000-0000-7000-8000-000000000000", 7, 2 },
		{ "00000000-0000-7000-bfff-000000000000", 7, 2 },
		{ "00000000-0000-4000-c000-000000000000", 4, 6 },
		{ "00000000-0000-4000-dfff-000000000000", 4, 6 },
		{ "00000000-0000-4000-e000-000000000000", 4, 7 },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		TlwUuid u = parsed(cases[i].text);

		g_test_message("%s", cases[i].text);
		g_assert_cmpint(tlw_uuid_version(u), ==, cases[i].version);
		g_assert_cmpint(tlw_uuid_variant(u), ==, cases[i].variant);
	}
}

static void
test_uuid_unix_ts_ms_only_for_v7(
	void
){
	static const gchar *const not_v7[] = {
		"00000000-0000-0000-0000-000000000000",
		"ffffffff-ffff-ffff-ffff-ffffffffffff",
		"919108f7-52d1-4320-9bac-f847db4148a8",
		"017f22e2-79b0-7cc3-d8c4-dc0c0c07398f",
		"017f22e2-79b0-7cc3-18c4-dc0c0c07398f",
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(not_v7); i++) {
		g_test_message("%s", not_v7[i]);
		g_assert_false(tlw_uuid_unix_ts_ms(parsed(not_v7[i])).has);
	}
}

static void
test_uuid_bytes(
	void
){
	g_autoptr(GArray) bytes = tlw_uuid_bytes(parsed(A6_TEXT));
	static const guint8 want[16] = {
		0x01, 0x7f, 0x22, 0xe2, 0x79, 0xb0, 0x7c, 0xc3,
		0x98, 0xc4, 0xdc, 0x0c, 0x0c, 0x07, 0x39, 0x8f
	};

	g_assert_cmpmem(bytes->data, bytes->len, want, sizeof want);
}

/* how a parse message shows one byte */
static gchar *
shown_byte(
	guint8    b
){
	if (b >= 0x20 && b < 0x7f)
		return g_strdup_printf("'%c'", b);
	return g_strdup_printf("'\\x%02x'", b);
}

static void
assert_message_is_ascii(
	const gchar    *message
){
	const guchar *p;

	for (p = (const guchar *)message; *p; p++)
		if (*p < 0x20 || *p >= 0x7f)
			g_error("raw byte 0x%02x in message: %s", *p, message);
}

static void
test_uuid_parse_length(
	void
){
	gint len;

	for (len = 0; len <= 80; len++) {
		g_autoptr(GError) error = NULL;
		g_autofree gchar *text = NULL;
		g_autofree gchar *want = NULL;
		TlwUuid u;

		if (len == 36)
			continue;
		text = g_strnfill(len, '0');
		g_assert_false(tlw_uuid_parse(text, &u, &error));
		g_assert_error(error, TLW_UUID_ERROR, TLW_UUID_ERROR_LENGTH);
		want = g_strdup_printf("uuid: 36 bytes expected, got %d", len);
		g_assert_cmpstr(error->message, ==, want);
	}
}

static void
test_uuid_parse_length_counts_bytes(
	void
){
	/* a valid UUID then a newline: 37 bytes; and 35 characters, the last
	 * of them two bytes long: 36 bytes, so its first byte is a bad digit */
	static const struct {
		const gchar    *text;
		gint            code;
		const gchar    *message;
	} cases[] = {
		{ A6_TEXT "\n", TLW_UUID_ERROR_LENGTH, "uuid: 36 bytes expected, got 37" },
		{ "017f22e2-79b0-7cc3-98c4-dc0c0c0739\xc3\xa9", TLW_UUID_ERROR_DIGIT,
			"uuid: hex digit expected at offset 34, found '\\xc3'" },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autoptr(GError) error = NULL;
		TlwUuid u;

		g_assert_false(tlw_uuid_parse(cases[i].text, &u, &error));
		g_assert_error(error, TLW_UUID_ERROR, cases[i].code);
		g_assert_cmpstr(error->message, ==, cases[i].message);
		assert_message_is_ascii(error->message);
	}
}

static void
test_uuid_parse_every_byte_at_every_offset(
	void
){
	static const gchar base[] = "00000000-0000-0000-0000-000000000000";
	gint offset;
	guint b;
	guint refused;

	refused = 0;
	for (offset = 0; offset < 36; offset++) {
		for (b = 1; b < 256; b++) {
			g_autoptr(GError) error = NULL;
			g_autofree gchar *want = NULL;
			g_autofree gchar *shown = shown_byte((guint8)b);
			gchar text[sizeof base];
			gboolean ok;
			TlwUuid u;

			memcpy(text, base, sizeof base);
			text[offset] = (gchar)b;
			ok = tlw_uuid_parse(text, &u, &error);
			if (is_hyphen_offset(offset)) {
				if (b == '-') {
					g_assert_true(ok);
					continue;
				}
				g_assert_false(ok);
				g_assert_error(error, TLW_UUID_ERROR, TLW_UUID_ERROR_HYPHEN);
				want = g_strdup_printf("uuid: '-' expected at offset %d, found %s",
					offset, shown);
			} else if (g_ascii_isxdigit((gchar)b)) {
				g_autofree gchar *again = NULL;
				g_autofree gchar *lower = g_ascii_strdown(text, -1);

				g_assert_true(ok);
				again = tlw_uuid_to_str(u);
				g_assert_cmpstr(again, ==, lower);
				continue;
			} else if (b == '-') {
				g_assert_false(ok);
				g_assert_error(error, TLW_UUID_ERROR, TLW_UUID_ERROR_HYPHEN);
				want = g_strdup_printf("uuid: '-' at offset %d, where a hex digit belongs "
					"(hyphens go at offsets %s)", offset, hyphen_offsets_text);
			} else {
				g_assert_false(ok);
				g_assert_error(error, TLW_UUID_ERROR, TLW_UUID_ERROR_DIGIT);
				want = g_strdup_printf("uuid: hex digit expected at offset %d, found %s",
					offset, shown);
			}
			g_assert_cmpstr(error->message, ==, want);
			assert_message_is_ascii(error->message);
			refused++;
		}
	}
	g_test_message("%u bad texts refused, each with its code", refused);
}

static void
test_uuid_parse_reports_the_first_fault(
	void
){
	g_autoptr(GError) error = NULL;
	TlwUuid u;

	/* a bad digit at 2 comes before the missing hyphen at 8 */
	g_assert_false(tlw_uuid_parse("00g00000_0000-0000-0000-000000000000", &u, &error));
	g_assert_error(error, TLW_UUID_ERROR, TLW_UUID_ERROR_DIGIT);
	g_assert_cmpstr(error->message, ==, "uuid: hex digit expected at offset 2, found 'g'");
}

static void
test_uuid_round_trip(
	void
){
	guint n;

	for (n = 0; n < 10000; n++) {
		TlwUuid u = random_uuid();
		g_autofree gchar *text = tlw_uuid_to_str(u);
		g_autofree gchar *mixed = g_strdup(text);
		TlwUuid back;
		guint i;

		g_assert_cmpuint(strlen(text), ==, 36);
		for (i = 0; i < 36; i++) {
			if (is_hyphen_offset(i))
				g_assert_cmpint(text[i], ==, '-');
			else
				g_assert_true(g_ascii_isdigit(text[i]) || (text[i] >= 'a' && text[i] <= 'f'));
			if (g_test_rand_bit())
				mixed[i] = g_ascii_toupper(mixed[i]);
		}
		back = parsed(text);
		g_assert_cmpmem(back.bytes, 16, u.bytes, 16);
		back = parsed(mixed);
		g_assert_cmpmem(back.bytes, 16, u.bytes, 16);
	}
}

static void
test_uuid_order_is_unsigned_bytes(
	void
){
	TlwUuid low;
	TlwUuid high;
	guint n;

	/* 0x80 is after 0x7f: unsigned, not signed, bytes */
	low = parsed("7fffffff-ffff-ffff-ffff-ffffffffffff");
	high = parsed("80000000-0000-0000-0000-000000000000");
	g_assert_cmpint(tlw_uuid_cmp(low, high), <, 0);
	g_assert_cmpint(tlw_uuid_cmp(high, low), >, 0);
	low = parsed("00000000-0000-0000-0000-00000000007f");
	high = parsed("00000000-0000-0000-0000-000000000080");
	g_assert_cmpint(tlw_uuid_cmp(low, high), <, 0);
	for (n = 0; n < 10000; n++) {
		TlwUuid a = random_uuid();
		TlwUuid b = n % 4 == 0 ? a : random_uuid();
		g_autofree gchar *ta = tlw_uuid_to_str(a);
		g_autofree gchar *tb = tlw_uuid_to_str(b);

		if (n % 8 == 1) {
			b = a;
			b.bytes[g_test_rand_int_range(0, 16)] ^= (guint8)g_test_rand_int_range(1, 256);
			g_free(tb);
			tb = tlw_uuid_to_str(b);
		}
		g_assert_cmpint(sign_of(tlw_uuid_cmp(a, b)), ==, sign_of(memcmp(a.bytes, b.bytes, 16)));
		g_assert_cmpint(sign_of(tlw_uuid_cmp(a, b)), ==, sign_of(strcmp(ta, tb)));
		g_assert_cmpint(sign_of(tlw_uuid_cmp(b, a)), ==, -sign_of(tlw_uuid_cmp(a, b)));
		g_assert_cmpint(tlw_uuid_eq(a, b), ==, memcmp(a.bytes, b.bytes, 16) == 0);
		g_assert_cmpint(tlw_uuid_cmp(a, a), ==, 0);
		g_assert_true(tlw_uuid_eq(a, a));
	}
}

static void
test_uuid_nil_is_all_zero(
	void
){
	TlwUuid nil = tlw_uuid_nil();
	TlwUuid parsed_nil = parsed("00000000-0000-0000-0000-000000000000");

	g_assert_true(tlw_uuid_eq(nil, parsed_nil));
	g_assert_cmpint(tlw_uuid_variant(nil), ==, 0);
}

static void
test_uuid_map_new_holds_one_value_per_uuid(
	void
){
	g_autoptr(GHashTable) map = tlw_uuid_map_new(g_free);
	TlwUuid a = parsed("017f22e2-79b0-7cc3-98c4-dc0c0c07398f");
	TlwUuid same_as_a = parsed("017F22E2-79B0-7CC3-98C4-DC0C0C07398F");

	g_hash_table_replace(map, tlw_uuid_box(a), g_strdup("first"));
	g_hash_table_replace(map, tlw_uuid_box(same_as_a), g_strdup("second"));
	g_assert_cmpuint(g_hash_table_size(map), ==, 1);
	g_assert_cmpstr(g_hash_table_lookup(map, &a), ==, "second");
	g_assert_true(g_hash_table_remove(map, &same_as_a));
	g_assert_cmpuint(g_hash_table_size(map), ==, 0);
}

static void
test_uuid_map_keys_sorted_in_byte_order(
	void
){
	g_autoptr(GHashTable) map = tlw_uuid_map_new(NULL);
	g_autoptr(GArray) keys = NULL;
	guint n;
	guint i;

	for (n = 0; n < 1000; n++)
		g_hash_table_add(map, tlw_uuid_box(random_uuid()));
	keys = tlw_map_uuid_keys_sorted(map);
	g_assert_cmpuint(keys->len, ==, g_hash_table_size(map));
	for (i = 1; i < keys->len; i++)
		g_assert_cmpint(tlw_uuid_cmp(g_array_index(keys, TlwUuid, i - 1),
			g_array_index(keys, TlwUuid, i)), <, 0);
	for (i = 0; i < keys->len; i++)
		g_assert_true(g_hash_table_contains(map, &g_array_index(keys, TlwUuid, i)));
}

static GHashTable *
uuid_set_new(
	void
){
	return g_hash_table_new_full(tlw_uuid_hash, tlw_uuid_equal,
		(GDestroyNotify)tlw_uuid_free, NULL);
}

static void
test_uuid_equal_uuids_are_one_key(
	void
){
	g_autoptr(GHashTable) set = uuid_set_new();

	g_hash_table_add(set, tlw_uuid_box(parsed(A6_TEXT)));
	g_hash_table_add(set, tlw_uuid_box(parsed("017F22E2-79B0-7CC3-98C4-DC0C0C07398F")));
	g_assert_cmpuint(g_hash_table_size(set), ==, 1);
	{
		TlwUuid probe = parsed(A6_TEXT);
		TlwUuid nil = parsed("00000000-0000-0000-0000-000000000000");
		g_autofree gpointer *keys = g_hash_table_get_keys_as_array(set, NULL);

		g_assert_false(g_hash_table_contains(set, &nil));
		g_assert_true(g_hash_table_contains(set, &probe));
		g_assert_cmpuint(tlw_uuid_hash(&probe), ==, tlw_uuid_hash(keys[0]));
	}
}

static void
test_uuid_same_millisecond_are_distinct_keys(
	void
){
	g_autoptr(GHashTable) set = uuid_set_new();
	TlwUuidV7State state;
	guint8 random[TLW_UUID_V7_RANDOM_BYTES];
	guint n;

	memset(&state, 0, sizeof state);
	for (n = 0; n < 10000; n++) {
		TlwUuid u;
		guint i;

		for (i = 0; i < sizeof random; i++)
			random[i] = (guint8)g_test_rand_int_range(0, 256);
		u = tlw_uuid_v7_next(&state, A6_UNIX_TS_MS, random);
		g_assert_cmpint(v7_ms(u), ==, A6_UNIX_TS_MS);
		g_hash_table_add(set, tlw_uuid_box(u));
	}
	g_assert_cmpuint(g_hash_table_size(set), ==, 10000);
}

static void
test_uuid_boxed_type(
	void
){
	TlwUuid u = parsed(A6_TEXT);
	TlwUuid *copy;
	GValue value = G_VALUE_INIT;

	g_assert_true(G_TYPE_IS_BOXED(TLW_TYPE_UUID));
	g_assert_cmpstr(g_type_name(TLW_TYPE_UUID), ==, "TlwUuid");
	copy = g_boxed_copy(TLW_TYPE_UUID, &u);
	g_assert_true(copy != &u);
	g_assert_true(tlw_uuid_eq(*copy, u));
	g_value_init(&value, TLW_TYPE_UUID);
	g_value_take_boxed(&value, copy);
	g_assert_true(tlw_uuid_eq(*(TlwUuid *)g_value_get_boxed(&value), u));
	g_value_unset(&value);
}

static void
test_uuid_opt(
	void
){
	TlwUuid u = parsed(A6_TEXT);
	TlwOptUuid some = tlw_opt_uuid_some(u);
	TlwOptUuid none = tlw_opt_uuid_none();

	g_assert_true(some.has);
	g_assert_true(tlw_uuid_eq(some.val, u));
	g_assert_false(none.has);
}

static void
test_uuid_literal(
	void
){
	if (g_test_subprocess()) {
		(void)tlw_uuid_literal("not a uuid");
		return;
	}
	g_assert_true(tlw_uuid_eq(tlw_uuid_literal(A6_TEXT), parsed(A6_TEXT)));
	g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_failed();
	g_test_trap_assert_stderr("*tallow: panic: uuid: 36 bytes expected, got 10*");
}

static void
fill(
	guint8    *random,
	guint8     seed_byte,
	guint32    step_minus_one
){
	memset(random, seed_byte, 10);
	random[10] = (guint8)(step_minus_one >> 24);
	random[11] = (guint8)(step_minus_one >> 16);
	random[12] = (guint8)(step_minus_one >> 8);
	random[13] = (guint8)step_minus_one;
}

static void
assert_v7(
	TlwUuid    u,
	gint64     ms
){
	g_assert_cmpint(tlw_uuid_version(u), ==, 7);
	g_assert_cmpint(tlw_uuid_variant(u), ==, 2);
	g_assert_cmpint(v7_ms(u), ==, ms);
}

static void
test_uuid_v7_next_seeds_with_room_to_grow(
	void
){
	TlwUuidV7State state;
	guint8 random[TLW_UUID_V7_RANDOM_BYTES];
	guint16 rand_a;
	guint64 rand_b;
	TlwUuid u;

	memset(&state, 0, sizeof state);
	fill(random, 0xff, 0);
	u = tlw_uuid_v7_next(&state, 1000, random);
	assert_v7(u, 1000);
	v7_counter(u, &rand_a, &rand_b);
	/* the counter's top bit is held 0 at each new millisecond */
	g_assert_cmphex(rand_a, ==, 0x7ff);
	g_assert_cmphex(rand_b, ==, TWO_POW_62 - 1);
	g_assert_true(state.seeded);
	g_assert_cmpint(state.unix_ts_ms, ==, 1000);
	g_assert_cmphex(state.rand_a, ==, 0x7ff);
	g_assert_cmphex(state.rand_b, ==, TWO_POW_62 - 1);
}

static void
test_uuid_v7_next_steps_within_a_millisecond(
	void
){
	TlwUuidV7State state;
	guint8 random[TLW_UUID_V7_RANDOM_BYTES];
	guint16 rand_a;
	guint64 rand_b;
	TlwUuid first;
	TlwUuid second;
	TlwUuid third;
	TlwUuid fourth;

	memset(&state, 0, sizeof state);
	fill(random, 0x00, 0);
	first = tlw_uuid_v7_next(&state, 5000, random);
	v7_counter(first, &rand_a, &rand_b);
	g_assert_cmphex(rand_a, ==, 0);
	g_assert_cmphex(rand_b, ==, 0);

	/* the smallest step, 1 */
	fill(random, 0xff, 0);
	second = tlw_uuid_v7_next(&state, 5000, random);
	assert_v7(second, 5000);
	v7_counter(second, &rand_a, &rand_b);
	g_assert_cmphex(rand_a, ==, 0);
	g_assert_cmphex(rand_b, ==, 1);

	/* the largest step, 2^32 */
	fill(random, 0xff, G_MAXUINT32);
	third = tlw_uuid_v7_next(&state, 5000, random);
	v7_counter(third, &rand_a, &rand_b);
	g_assert_cmphex(rand_b, ==, G_GUINT64_CONSTANT(1) + (G_GUINT64_CONSTANT(1) << 32));

	/* rand_b carries into rand_a */
	state.rand_b = TWO_POW_62 - 1;
	fill(random, 0xff, 0);
	fourth = tlw_uuid_v7_next(&state, 5000, random);
	v7_counter(fourth, &rand_a, &rand_b);
	g_assert_cmphex(rand_a, ==, 1);
	g_assert_cmphex(rand_b, ==, 0);

	g_assert_cmpint(tlw_uuid_cmp(first, second), <, 0);
	g_assert_cmpint(tlw_uuid_cmp(second, third), <, 0);
	g_assert_cmpint(tlw_uuid_cmp(third, fourth), <, 0);
}

static void
test_uuid_v7_next_keeps_order_when_the_clock_goes_back(
	void
){
	TlwUuidV7State state;
	guint8 random[TLW_UUID_V7_RANDOM_BYTES];
	TlwUuid before;
	TlwUuid after;

	memset(&state, 0, sizeof state);
	fill(random, 0x42, 0);
	before = tlw_uuid_v7_next(&state, 9000, random);
	fill(random, 0x00, 6);
	after = tlw_uuid_v7_next(&state, 8000, random);
	assert_v7(after, 9000);
	g_assert_cmpint(tlw_uuid_cmp(before, after), <, 0);
}

static void
test_uuid_v7_next_reseeds_at_a_new_millisecond(
	void
){
	TlwUuidV7State state;
	guint8 random[TLW_UUID_V7_RANDOM_BYTES];
	guint16 rand_a;
	guint64 rand_b;
	TlwUuid before;
	TlwUuid after;

	memset(&state, 0, sizeof state);
	fill(random, 0x7f, 0);
	before = tlw_uuid_v7_next(&state, 9000, random);
	fill(random, 0x00, 0);
	after = tlw_uuid_v7_next(&state, 9001, random);
	assert_v7(after, 9001);
	v7_counter(after, &rand_a, &rand_b);
	g_assert_cmphex(rand_a, ==, 0);
	g_assert_cmphex(rand_b, ==, 0);
	g_assert_cmpint(tlw_uuid_cmp(before, after), <, 0);
}

static void
test_uuid_v7_next_overflow_moves_a_millisecond_ahead(
	void
){
	TlwUuidV7State state;
	guint8 random[TLW_UUID_V7_RANDOM_BYTES];
	guint16 rand_a;
	guint64 rand_b;
	TlwUuid before;
	TlwUuid after;

	memset(&state, 0, sizeof state);
	fill(random, 0x00, 0);
	(void)tlw_uuid_v7_next(&state, 9000, random);
	state.rand_a = 0xfff;
	state.rand_b = TWO_POW_62 - 3;
	fill(random, 0x00, 1);
	before = tlw_uuid_v7_next(&state, 9000, random);
	v7_counter(before, &rand_a, &rand_b);
	g_assert_cmphex(rand_a, ==, 0xfff);
	g_assert_cmphex(rand_b, ==, TWO_POW_62 - 1);

	/* one more step does not fit in 74 bits */
	fill(random, 0x33, 0);
	after = tlw_uuid_v7_next(&state, 9000, random);
	assert_v7(after, 9001);
	v7_counter(after, &rand_a, &rand_b);
	g_assert_cmphex(rand_a, ==, 0x333);
	g_assert_cmphex(rand_b, ==, G_GUINT64_CONSTANT(0x3333333333333333) & (TWO_POW_62 - 1));
	g_assert_cmpint(state.unix_ts_ms, ==, 9001);
	g_assert_cmpint(tlw_uuid_cmp(before, after), <, 0);
}

static void
test_uuid_v7_next_overflow_at_the_last_millisecond_panics(
	void
){
	if (g_test_subprocess()) {
		TlwUuidV7State state;
		guint8 random[TLW_UUID_V7_RANDOM_BYTES];

		memset(&state, 0, sizeof state);
		fill(random, 0x00, 0);
		(void)tlw_uuid_v7_next(&state, TWO_POW_48 - 1, random);
		state.rand_a = 0xfff;
		state.rand_b = TWO_POW_62 - 1;
		(void)tlw_uuid_v7_next(&state, TWO_POW_48 - 1, random);
		return;
	}
	g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_failed();
	g_test_trap_assert_stderr(
		"*tallow: panic: uuid_v7: the counter is full at the last millisecond, 2^48 - 1*");
}

static void
test_uuid_v7_increases(
	void
){
	gint64 start_ms;
	gint64 end_ms;
	TlwUuid last;
	guint n;

	start_ms = g_get_real_time() / 1000;
	last = tlw_uuid_v7();
	for (n = 0; n < 100000; n++) {
		TlwUuid next = tlw_uuid_v7();

		g_assert_cmpint(tlw_uuid_cmp(last, next), <, 0);
		last = next;
	}
	end_ms = g_get_real_time() / 1000;
	assert_v7(last, v7_ms(last));
	g_assert_cmpint(v7_ms(last), >=, start_ms);
	/* overflow can move the timestamp ahead, but not by much */
	g_assert_cmpint(v7_ms(last), <=, end_ms + 1000);
	g_assert_true(tlw_uuid_unix_ts_ms(last).has);
	g_assert_cmpint(tlw_uuid_unix_ts_ms(last).val, ==, v7_ms(last));
}

#define THREADS 8
#define PER_THREAD 20000

static gpointer
make_v7_run(
	gpointer    data
){
	TlwUuid *out = data;
	guint n;

	for (n = 0; n < PER_THREAD; n++)
		out[n] = tlw_uuid_v7();
	return NULL;
}

static void
test_uuid_v7_threads(
	void
){
	g_autoptr(GHashTable) set = uuid_set_new();
	GThread *threads[THREADS];
	TlwUuid *runs;
	guint t;
	guint n;

	runs = g_new0(TlwUuid, THREADS * PER_THREAD);
	for (t = 0; t < THREADS; t++)
		threads[t] = g_thread_new("uuid", make_v7_run, runs + t * PER_THREAD);
	for (t = 0; t < THREADS; t++)
		g_thread_join(threads[t]);
	for (t = 0; t < THREADS; t++) {
		const TlwUuid *run = runs + t * PER_THREAD;

		for (n = 0; n < PER_THREAD; n++) {
			if (n > 0)
				g_assert_cmpint(tlw_uuid_cmp(run[n - 1], run[n]), <, 0);
			g_hash_table_add(set, tlw_uuid_box(run[n]));
		}
	}
	g_assert_cmpuint(g_hash_table_size(set), ==, THREADS * PER_THREAD);
	g_free(runs);
}

#define FORKS 64
#define PER_CHILD 256

static gpointer
make_v7_until_told(
	gpointer    data
){
	volatile gint *stop = data;

	while (!g_atomic_int_get(stop))
		(void)tlw_uuid_v7();
	return NULL;
}

/* fork while another thread is making UUIDs: each child makes UUIDs of its
 * own (a held lock would hang it; the alarm turns that into a failure),
 * and none of them is one the parent or another child made */
static void
test_uuid_v7_fork(
	void
){
	g_autoptr(GHashTable) set = uuid_set_new();
	volatile gint stop = 0;
	GThread *busy;
	guint f;
	guint n;

	for (n = 0; n < PER_CHILD; n++)
		g_hash_table_add(set, tlw_uuid_box(tlw_uuid_v7()));
	busy = g_thread_new("uuid-busy", make_v7_until_told, (gpointer)&stop);
	for (f = 0; f < FORKS; f++) {
		TlwUuid got[PER_CHILD];
		gint fds[2];
		gint status;
		pid_t pid;
		gsize have;

		g_assert_cmpint(pipe(fds), ==, 0);
		pid = fork();
		g_assert_cmpint(pid, >=, 0);
		if (pid == 0) {
			TlwUuid made[PER_CHILD];

			close(fds[0]);
			alarm(10);
			for (n = 0; n < PER_CHILD; n++)
				made[n] = tlw_uuid_v7();
			if (write(fds[1], made, sizeof made) != (ssize_t)sizeof made)
				_exit(2);
			_exit(0);
		}
		close(fds[1]);
		have = 0;
		while (have < sizeof got) {
			ssize_t r = read(fds[0], (guint8 *)got + have, sizeof got - have);

			if (r <= 0)
				break;
			have += (gsize)r;
		}
		close(fds[0]);
		g_assert_cmpint(waitpid(pid, &status, 0), ==, pid);
		g_assert_true(WIFEXITED(status));
		g_assert_cmpint(WEXITSTATUS(status), ==, 0);
		g_assert_cmpuint(have, ==, sizeof got);
		for (n = 0; n < PER_CHILD; n++) {
			if (n > 0)
				g_assert_cmpint(tlw_uuid_cmp(got[n - 1], got[n]), <, 0);
			g_assert_false(g_hash_table_contains(set, &got[n]));
			g_hash_table_add(set, tlw_uuid_box(got[n]));
		}
		for (n = 0; n < PER_CHILD; n++) {
			TlwUuid mine = tlw_uuid_v7();

			g_assert_false(g_hash_table_contains(set, &mine));
			g_hash_table_add(set, tlw_uuid_box(mine));
		}
	}
	g_atomic_int_set(&stop, 1);
	g_thread_join(busy);
	g_assert_cmpuint(g_hash_table_size(set), ==, PER_CHILD * (1 + 2 * FORKS));
}

int
main(
	int     argc,
	char  **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/uuid/rfc/vectors-parse", test_uuid_rfc_vectors_parse);
	g_test_add_func("/uuid/rfc/a6-from-fields", test_uuid_rfc_a6_from_fields);
	g_test_add_func("/uuid/rfc/a6-from-octets", test_uuid_rfc_a6_from_octets);
	g_test_add_func("/uuid/v7-from/range", test_uuid_v7_from_range);
	g_test_add_func("/uuid/v7-from/refuses", test_uuid_v7_from_refuses);
	g_test_add_func("/uuid/version-variant", test_uuid_version_variant);
	g_test_add_func("/uuid/unix-ts-ms-only-for-v7", test_uuid_unix_ts_ms_only_for_v7);
	g_test_add_func("/uuid/bytes", test_uuid_bytes);
	g_test_add_func("/uuid/parse/length", test_uuid_parse_length);
	g_test_add_func("/uuid/parse/length-counts-bytes", test_uuid_parse_length_counts_bytes);
	g_test_add_func("/uuid/parse/every-byte-at-every-offset",
		test_uuid_parse_every_byte_at_every_offset);
	g_test_add_func("/uuid/parse/first-fault", test_uuid_parse_reports_the_first_fault);
	g_test_add_func("/uuid/round-trip", test_uuid_round_trip);
	g_test_add_func("/uuid/order-is-unsigned-bytes", test_uuid_order_is_unsigned_bytes);
	g_test_add_func("/uuid/map/equal-uuids-one-key", test_uuid_equal_uuids_are_one_key);
	g_test_add_func("/uuid/map/same-millisecond-distinct-keys",
		test_uuid_same_millisecond_are_distinct_keys);
	g_test_add_func("/uuid/map/new-holds-one-value-per-uuid",
		test_uuid_map_new_holds_one_value_per_uuid);
	g_test_add_func("/uuid/map/keys-sorted-in-byte-order", test_uuid_map_keys_sorted_in_byte_order);
	g_test_add_func("/uuid/nil", test_uuid_nil_is_all_zero);
	g_test_add_func("/uuid/boxed-type", test_uuid_boxed_type);
	g_test_add_func("/uuid/opt", test_uuid_opt);
	g_test_add_func("/uuid/literal", test_uuid_literal);
	g_test_add_func("/uuid/v7-next/seed", test_uuid_v7_next_seeds_with_room_to_grow);
	g_test_add_func("/uuid/v7-next/same-millisecond", test_uuid_v7_next_steps_within_a_millisecond);
	g_test_add_func("/uuid/v7-next/clock-back",
		test_uuid_v7_next_keeps_order_when_the_clock_goes_back);
	g_test_add_func("/uuid/v7-next/new-millisecond", test_uuid_v7_next_reseeds_at_a_new_millisecond);
	g_test_add_func("/uuid/v7-next/overflow", test_uuid_v7_next_overflow_moves_a_millisecond_ahead);
	g_test_add_func("/uuid/v7-next/overflow-at-the-last-millisecond",
		test_uuid_v7_next_overflow_at_the_last_millisecond_panics);
	g_test_add_func("/uuid/v7/increases", test_uuid_v7_increases);
	g_test_add_func("/uuid/v7/threads", test_uuid_v7_threads);
	g_test_add_func("/uuid/v7/fork", test_uuid_v7_fork);
	return g_test_run();
}
