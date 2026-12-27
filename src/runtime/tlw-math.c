/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-math.c - defined-overflow integer arithmetic and `**` (tallow 0.15).
 *
 * Overflow is detected with GCC's __builtin_*_overflow, which computes
 * the infinitely precise result and reports whether it fits; wrapping
 * arithmetic goes through guint64, where overflow is defined.
 */

#ifndef TALLOW_RT_COMPILATION
#define TALLOW_RT_COMPILATION
#endif
#include <stdlib.h>
#include "tallow-rt.h"

/* build an optional i64 */
static TlwOptI64
opt_i64(
	gboolean    has,
	gint64      val
){
	TlwOptI64 o;

	o.has = has;
	o.val = has ? val : 0;
	return o;
}

guint64
tlw_pow_u64(
	guint64    base,
	guint64    exp
){
	guint64 result;

	/* square-and-multiply over the bits of exp; guint64 wraps */
	result = 1;
	while (exp > 0) {
		if (exp & 1)
			result *= base;
		base *= base;
		exp >>= 1;
	}
	return result;
}

gint64
tlw_pow_i64(
	gint64    base,
	gint64    exp
){
	if (exp < 0)
		tlw_panic("negative exponent in an integer `**`");
	/* two's complement multiplication is the same bits as unsigned */
	return (gint64)tlw_pow_u64((guint64)base, (guint64)exp);
}

TlwOptI64
tlw_checked_add_i64(
	gint64    a,
	gint64    b
){
	gint64 r;
	gboolean over;

	over = __builtin_add_overflow(a, b, &r);
	return opt_i64(!over, r);
}

TlwOptI64
tlw_checked_sub_i64(
	gint64    a,
	gint64    b
){
	gint64 r;
	gboolean over;

	over = __builtin_sub_overflow(a, b, &r);
	return opt_i64(!over, r);
}

TlwOptI64
tlw_checked_mul_i64(
	gint64    a,
	gint64    b
){
	gint64 r;
	gboolean over;

	over = __builtin_mul_overflow(a, b, &r);
	return opt_i64(!over, r);
}

TlwOptI64
tlw_mul_div_i64(
	gint64    a,
	gint64    b,
	gint64    d
){
	__int128 wide;
	__int128 q;

	/* the product is exact in 128 bits (|a*b| < 2^126); the quotient
	 * truncates toward zero like `/` and must fit back in an i64 */
	if (d == 0)
		return opt_i64(FALSE, 0);
	wide = (__int128)a * (__int128)b;
	q = wide / (__int128)d;
	if (q > (__int128)G_MAXINT64 || q < (__int128)G_MININT64)
		return opt_i64(FALSE, 0);
	return opt_i64(TRUE, (gint64)q);
}

TlwOptI64
tlw_mul_mod_i64(
	gint64    a,
	gint64    b,
	gint64    d
){
	__int128 wide;

	/* the remainder of the exact product, the sign of the dividend like
	 * `%`; |r| < |d| so it always fits */
	if (d == 0)
		return opt_i64(FALSE, 0);
	wide = (__int128)a * (__int128)b;
	return opt_i64(TRUE, (gint64)(wide % (__int128)d));
}

TlwOptI64
tlw_checked_pow_i64(
	gint64    base,
	gint64    exp
){
	gint64 result;

	if (exp < 0)
		return opt_i64(FALSE, 0);
	/* square-and-multiply, failing as soon as a step overflows; the base
	 * is only squared while bits of exp remain to use it */
	result = 1;
	while (exp > 0) {
		if ((exp & 1) && __builtin_mul_overflow(result, base, &result))
			return opt_i64(FALSE, 0);
		exp >>= 1;
		if (exp > 0 && __builtin_mul_overflow(base, base, &base))
			return opt_i64(FALSE, 0);
	}
	return opt_i64(TRUE, result);
}

TlwOptI64
tlw_checked_div_i64(
	gint64    a,
	gint64    b
){
	if (b == 0 || (a == G_MININT64 && b == -1))
		return opt_i64(FALSE, 0);
	return opt_i64(TRUE, a / b);
}

gint64
tlw_wrapping_add_i64(
	gint64    a,
	gint64    b
){
	return (gint64)((guint64)a + (guint64)b);
}

gint64
tlw_wrapping_sub_i64(
	gint64    a,
	gint64    b
){
	return (gint64)((guint64)a - (guint64)b);
}

gint64
tlw_wrapping_mul_i64(
	gint64    a,
	gint64    b
){
	return (gint64)((guint64)a * (guint64)b);
}

gint64
tlw_saturating_add_i64(
	gint64    a,
	gint64    b
){
	gint64 r;

	/* an overflowing sum has the sign of its operands */
	if (__builtin_add_overflow(a, b, &r))
		return a < 0 ? G_MININT64 : G_MAXINT64;
	return r;
}

gint64
tlw_saturating_sub_i64(
	gint64    a,
	gint64    b
){
	gint64 r;

	/* a - b overflows towards the sign of a */
	if (__builtin_sub_overflow(a, b, &r))
		return a < 0 ? G_MININT64 : G_MAXINT64;
	return r;
}

gint64
tlw_saturating_mul_i64(
	gint64    a,
	gint64    b
){
	gint64 r;

	/* the product's sign is negative when exactly one operand is */
	if (__builtin_mul_overflow(a, b, &r))
		return ((a < 0) != (b < 0)) ? G_MININT64 : G_MAXINT64;
	return r;
}

gint64
tlw_div_floor_i64(
	gint64    a,
	gint64    b
){
	gint64 q;

	if (b == 0)
		tlw_panic("division by zero");
	if (a == G_MININT64 && b == -1)
		return G_MININT64;
	/* C truncates; step down when the signs differ and it was inexact */
	q = a / b;
	if ((a % b != 0) && ((a < 0) != (b < 0)))
		q -= 1;
	return q;
}

gint64
tlw_mod_floor_i64(
	gint64    a,
	gint64    b
){
	gint64 r;

	if (b == 0)
		tlw_panic("division by zero");
	if (b == -1)
		return 0;
	/* C's remainder has the sign of a; move it to the sign of b */
	r = a % b;
	if (r != 0 && ((r < 0) != (b < 0)))
		r += b;
	return r;
}

gint64
tlw_gcd_i64(
	gint64    a,
	gint64    b
){
	guint64 x;
	guint64 y;
	guint64 t;

	/* Euclid on magnitudes; unsigned so |G_MININT64| is representable */
	x = a < 0 ? (guint64)0 - (guint64)a : (guint64)a;
	y = b < 0 ? (guint64)0 - (guint64)b : (guint64)b;
	while (y != 0) {
		t = x % y;
		x = y;
		y = t;
	}
	return (gint64)x;
}

gint64
tlw_isqrt_i64(
	gint64    n
){
	gint64 r;

	if (n < 0)
		tlw_panic("square root of a negative integer");
	/* start from the floating estimate, then correct it exactly */
	r = (gint64)sqrt((gdouble)n);
	while (r > 0 && r > n / r)
		r -= 1;
	while ((r + 1) <= n / (r + 1))
		r += 1;
	return r;
}

gboolean
tlw_f64_is_nan(
	gdouble    x
){
	return isnan(x) ? TRUE : FALSE;
}

gboolean
tlw_f64_is_finite(
	gdouble    x
){
	return isfinite(x) ? TRUE : FALSE;
}

void
tlw_overflow_panic(
	const gchar    *op,
	gint64          a,
	gint64          b,
	const gchar    *where
){
	g_autofree gchar *msg = g_strdup_printf("integer overflow: %" G_GINT64_FORMAT " %s %" G_GINT64_FORMAT
	                                        " (%s)", a, op, b, where);

	tlw_panic(msg);
	abort();
}

static void G_GNUC_NORETURN
div_zero_panic(
	const gchar    *where
){
	g_autofree gchar *msg = g_strdup_printf("division by zero (%s)", where);

	tlw_panic(msg);
	abort();
}

gint64
tlw_trap_div(
	gint64          a,
	gint64          b,
	gint64          min,
	const gchar    *where
){
	if (G_UNLIKELY(b == 0))
		div_zero_panic(where);
	if (b == -1) {
		if (G_UNLIKELY(min != 0 && a == min))
			tlw_overflow_panic("/", a, b, where);
		/* wraps where C would trap */
		return (gint64)(0 - (guint64)a);
	}
	return a / b;
}

gint64
tlw_trap_mod(
	gint64          a,
	gint64          b,
	const gchar    *where
){
	if (G_UNLIKELY(b == 0))
		div_zero_panic(where);
	return b == -1 ? 0 : a % b;
}

guint64
tlw_trap_nonzero(
	guint64         b,
	const gchar    *where
){
	if (G_UNLIKELY(b == 0))
		div_zero_panic(where);
	return b;
}

gint64
tlw_trap_pow_i64(
	gint64          base,
	gint64          exp,
	gint64          lo,
	gint64          hi,
	const gchar    *where
){
	TlwOptI64 r;

	if (exp < 0)
		return tlw_pow_i64(base, exp);
	r = tlw_checked_pow_i64(base, exp);
	if (!r.has || r.val < lo || r.val > hi)
		tlw_overflow_panic("**", base, exp, where);
	return r.val;
}
