/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-math.h - integer arithmetic with defined overflow, `**`, and the
 * small numeric helpers behind `tallow.math` (tallow 0.15).
 *
 * Plain `+ - *` on Tallow integers are C arithmetic: signed overflow is
 * undefined there. These functions give each case a defined meaning:
 * checked (an optional, `none` on overflow), wrapping (two's complement)
 * and saturating (clamped to the type's range).
 */

#if !defined(TALLOW_RT_INSIDE) && !defined(TALLOW_RT_COMPILATION)
#error "Only <tallow-rt.h> can be included directly."
#endif

#ifndef TLW_MATH_H
#define TLW_MATH_H

#include <glib.h>
#include <math.h>
#include "tlw-types.h"

G_BEGIN_DECLS

/**
 * tlw_pow_i64:
 * @base: the base
 * @exp: the exponent, at least 0
 *
 * `base ** exp` by squaring, wrapping on overflow. A negative @exp
 * panics (an integer power has no fractional result).
 *
 * Returns: the power
 */
gint64
tlw_pow_i64(
	gint64    base,
	gint64    exp
);

/**
 * tlw_pow_u64:
 * @base: the base
 * @exp: the exponent
 *
 * `base ** exp` by squaring, wrapping modulo 2^64.
 *
 * Returns: the power
 */
guint64
tlw_pow_u64(
	guint64    base,
	guint64    exp
);

/**
 * tlw_checked_add_i64: (skip)
 * @a: an operand
 * @b: an operand
 *
 * Returns a scalar optional; for generated code, not introspection.
 *
 * Returns: `a + b`, or none when it overflows
 */
TlwOptI64
tlw_checked_add_i64(
	gint64    a,
	gint64    b
);

/**
 * tlw_checked_sub_i64: (skip)
 * @a: an operand
 * @b: an operand
 *
 * Returns: `a - b`, or none when it overflows
 */
TlwOptI64
tlw_checked_sub_i64(
	gint64    a,
	gint64    b
);

/**
 * tlw_checked_mul_i64: (skip)
 * @a: an operand
 * @b: an operand
 *
 * Returns: `a * b`, or none when it overflows
 */
TlwOptI64
tlw_checked_mul_i64(
	gint64    a,
	gint64    b
);

/**
 * tlw_mul_div_i64: (skip)
 * @a: a factor
 * @b: a factor
 * @d: the divisor
 *
 * `a * b / d` with the product exact in 128 bits (tallow 0.35.4), so a
 * scale-by-ratio does not overflow in the middle. The quotient truncates
 * toward zero, like `/`.
 *
 * Returns: the quotient, or none when @d is 0 or it does not fit an i64
 */
TlwOptI64
tlw_mul_div_i64(
	gint64    a,
	gint64    b,
	gint64    d
);

/**
 * tlw_mul_mod_i64: (skip)
 * @a: a factor
 * @b: a factor
 * @d: the divisor
 *
 * The remainder of `a * b / d` with the product exact in 128 bits
 * (tallow 0.35.4); it has the sign of `a * b`, like `%`. With
 * tlw_mul_div_i64() it gives any rounding of a ratio exactly.
 *
 * Returns: the remainder, or none when @d is 0
 */
TlwOptI64
tlw_mul_mod_i64(
	gint64    a,
	gint64    b,
	gint64    d
);

/**
 * tlw_checked_pow_i64: (skip)
 * @base: the base
 * @exp: the exponent
 *
 * Returns: `base ** exp`, or none when it overflows or @exp is negative
 */
TlwOptI64
tlw_checked_pow_i64(
	gint64    base,
	gint64    exp
);

/**
 * tlw_checked_div_i64: (skip)
 * @a: the dividend
 * @b: the divisor
 *
 * Returns: `a / b` truncated, or none for a zero divisor or MIN / -1
 */
TlwOptI64
tlw_checked_div_i64(
	gint64    a,
	gint64    b
);

/**
 * tlw_wrapping_add_i64:
 * @a: an operand
 * @b: an operand
 *
 * Returns: `a + b` modulo 2^64, as a two's complement value
 */
gint64
tlw_wrapping_add_i64(
	gint64    a,
	gint64    b
);

/**
 * tlw_wrapping_sub_i64:
 * @a: an operand
 * @b: an operand
 *
 * Returns: `a - b` modulo 2^64, as a two's complement value
 */
gint64
tlw_wrapping_sub_i64(
	gint64    a,
	gint64    b
);

/**
 * tlw_wrapping_mul_i64:
 * @a: an operand
 * @b: an operand
 *
 * Returns: `a * b` modulo 2^64, as a two's complement value
 */
gint64
tlw_wrapping_mul_i64(
	gint64    a,
	gint64    b
);

/**
 * tlw_saturating_add_i64:
 * @a: an operand
 * @b: an operand
 *
 * Returns: `a + b` clamped to [G_MININT64, G_MAXINT64]
 */
gint64
tlw_saturating_add_i64(
	gint64    a,
	gint64    b
);

/**
 * tlw_saturating_sub_i64:
 * @a: an operand
 * @b: an operand
 *
 * Returns: `a - b` clamped to [G_MININT64, G_MAXINT64]
 */
gint64
tlw_saturating_sub_i64(
	gint64    a,
	gint64    b
);

/**
 * tlw_saturating_mul_i64:
 * @a: an operand
 * @b: an operand
 *
 * Returns: `a * b` clamped to [G_MININT64, G_MAXINT64]
 */
gint64
tlw_saturating_mul_i64(
	gint64    a,
	gint64    b
);

/**
 * tlw_div_floor_i64:
 * @a: the dividend
 * @b: the divisor, not 0
 *
 * Division rounding towards negative infinity (`-7 / 2` is -4). Panics
 * on a zero divisor.
 *
 * Returns: the floored quotient
 */
gint64
tlw_div_floor_i64(
	gint64    a,
	gint64    b
);

/**
 * tlw_mod_floor_i64:
 * @a: the dividend
 * @b: the divisor, not 0
 *
 * The remainder that goes with tlw_div_floor_i64(): it has the sign of
 * @b (`-7 mod 2` is 1). Panics on a zero divisor.
 *
 * Returns: the remainder
 */
gint64
tlw_mod_floor_i64(
	gint64    a,
	gint64    b
);

/**
 * tlw_gcd_i64:
 * @a: an integer
 * @b: an integer
 *
 * Returns: the greatest common divisor of |a| and |b| (0 for 0 and 0)
 */
gint64
tlw_gcd_i64(
	gint64    a,
	gint64    b
);

/**
 * tlw_isqrt_i64:
 * @n: an integer, at least 0
 *
 * Panics on a negative @n.
 *
 * Returns: the largest r with r * r <= n
 */
gint64
tlw_isqrt_i64(
	gint64    n
);

/**
 * tlw_f64_is_nan:
 * @x: a double
 *
 * Returns: whether @x is NaN
 */
gboolean
tlw_f64_is_nan(
	gdouble    x
);

/**
 * tlw_f64_is_finite:
 * @x: a double
 *
 * Returns: whether @x is neither infinite nor NaN
 */
gboolean
tlw_f64_is_finite(
	gdouble    x
);

G_END_DECLS

#endif /* TLW_MATH_H */
