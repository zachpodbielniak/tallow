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

/**
 * tlw_overflow_panic: (skip)
 * @op: the operator, "+"
 * @a: its left operand
 * @b: its right operand
 * @where: "FILE:LINE" of the operation
 *
 * Panics with the operation that does not fit its type.
 */
void
tlw_overflow_panic(
	const gchar    *op,
	gint64          a,
	gint64          b,
	const gchar    *where
) G_GNUC_NORETURN;

/**
 * tlw_trap_pow_i64: (skip)
 * @base: an integer
 * @exp: the exponent, at least 0
 * @lo: the smallest value of the result's type
 * @hi: its largest
 * @where: "FILE:LINE" of the operation
 *
 * @base ** @exp, panicking when it does not fit [@lo, @hi].
 *
 * Returns: the power
 */
gint64
tlw_trap_pow_i64(
	gint64          base,
	gint64          exp,
	gint64          lo,
	gint64          hi,
	const gchar    *where
);

/**
 * tlw_trap_div: (skip)
 * @a: the dividend
 * @b: the divisor
 * @min: the smallest value of the operands' signed type, or 0 when a result
 *   that does not fit wraps
 * @where: "FILE:LINE" of the operation
 *
 * @a / @b, panicking when @b is 0 or the result does not fit (@min / -1). C
 * leaves both undefined.
 *
 * Returns: the quotient
 */
gint64
tlw_trap_div(
	gint64          a,
	gint64          b,
	gint64          min,
	const gchar    *where
);

/**
 * tlw_trap_mod: (skip)
 * @a: the dividend
 * @b: the divisor
 * @where: "FILE:LINE" of the operation
 *
 * @a % @b, panicking when @b is 0; 0 for a @b of -1.
 *
 * Returns: the remainder
 */
gint64
tlw_trap_mod(
	gint64          a,
	gint64          b,
	const gchar    *where
);

/**
 * tlw_trap_nonzero: (skip)
 * @b: an unsigned divisor
 * @where: "FILE:LINE" of the operation
 *
 * Panics when @b is 0.
 *
 * Returns: @b
 */
guint64
tlw_trap_nonzero(
	guint64         b,
	const gchar    *where
);

/*
 * tlw_trap_OP_TYPE (0.40): signed `+ - *` that panic when the result does
 * not fit the type, and tlw_trap_OP_to_TYPE for `x += e`. `tallow build`,
 * run, test and fuzz write these for the plain operators; see
 * docs/language/math.org#overflow.
 */
#ifndef __GI_SCANNER__

static inline gint8
tlw_trap_add_i8(
	gint64          a,
	gint64          b,
	const gchar    *where
){
	gint8 r;

	if (G_UNLIKELY(__builtin_add_overflow(a, b, &r)))
		tlw_overflow_panic("+", a, b, where);
	return r;
}

static inline void
tlw_trap_add_to_i8(
	gint8          *x,
	gint64          b,
	const gchar    *where
){
	*x = tlw_trap_add_i8(*x, b, where);
}

static inline gint8
tlw_trap_sub_i8(
	gint64          a,
	gint64          b,
	const gchar    *where
){
	gint8 r;

	if (G_UNLIKELY(__builtin_sub_overflow(a, b, &r)))
		tlw_overflow_panic("-", a, b, where);
	return r;
}

static inline void
tlw_trap_sub_to_i8(
	gint8          *x,
	gint64          b,
	const gchar    *where
){
	*x = tlw_trap_sub_i8(*x, b, where);
}

static inline gint8
tlw_trap_mul_i8(
	gint64          a,
	gint64          b,
	const gchar    *where
){
	gint8 r;

	if (G_UNLIKELY(__builtin_mul_overflow(a, b, &r)))
		tlw_overflow_panic("*", a, b, where);
	return r;
}

static inline void
tlw_trap_mul_to_i8(
	gint8          *x,
	gint64          b,
	const gchar    *where
){
	*x = tlw_trap_mul_i8(*x, b, where);
}

static inline gint16
tlw_trap_add_i16(
	gint64          a,
	gint64          b,
	const gchar    *where
){
	gint16 r;

	if (G_UNLIKELY(__builtin_add_overflow(a, b, &r)))
		tlw_overflow_panic("+", a, b, where);
	return r;
}

static inline void
tlw_trap_add_to_i16(
	gint16         *x,
	gint64          b,
	const gchar    *where
){
	*x = tlw_trap_add_i16(*x, b, where);
}

static inline gint16
tlw_trap_sub_i16(
	gint64          a,
	gint64          b,
	const gchar    *where
){
	gint16 r;

	if (G_UNLIKELY(__builtin_sub_overflow(a, b, &r)))
		tlw_overflow_panic("-", a, b, where);
	return r;
}

static inline void
tlw_trap_sub_to_i16(
	gint16         *x,
	gint64          b,
	const gchar    *where
){
	*x = tlw_trap_sub_i16(*x, b, where);
}

static inline gint16
tlw_trap_mul_i16(
	gint64          a,
	gint64          b,
	const gchar    *where
){
	gint16 r;

	if (G_UNLIKELY(__builtin_mul_overflow(a, b, &r)))
		tlw_overflow_panic("*", a, b, where);
	return r;
}

static inline void
tlw_trap_mul_to_i16(
	gint16         *x,
	gint64          b,
	const gchar    *where
){
	*x = tlw_trap_mul_i16(*x, b, where);
}

static inline gint32
tlw_trap_add_i32(
	gint64          a,
	gint64          b,
	const gchar    *where
){
	gint32 r;

	if (G_UNLIKELY(__builtin_add_overflow(a, b, &r)))
		tlw_overflow_panic("+", a, b, where);
	return r;
}

static inline void
tlw_trap_add_to_i32(
	gint32         *x,
	gint64          b,
	const gchar    *where
){
	*x = tlw_trap_add_i32(*x, b, where);
}

static inline gint32
tlw_trap_sub_i32(
	gint64          a,
	gint64          b,
	const gchar    *where
){
	gint32 r;

	if (G_UNLIKELY(__builtin_sub_overflow(a, b, &r)))
		tlw_overflow_panic("-", a, b, where);
	return r;
}

static inline void
tlw_trap_sub_to_i32(
	gint32         *x,
	gint64          b,
	const gchar    *where
){
	*x = tlw_trap_sub_i32(*x, b, where);
}

static inline gint32
tlw_trap_mul_i32(
	gint64          a,
	gint64          b,
	const gchar    *where
){
	gint32 r;

	if (G_UNLIKELY(__builtin_mul_overflow(a, b, &r)))
		tlw_overflow_panic("*", a, b, where);
	return r;
}

static inline void
tlw_trap_mul_to_i32(
	gint32         *x,
	gint64          b,
	const gchar    *where
){
	*x = tlw_trap_mul_i32(*x, b, where);
}

static inline gint64
tlw_trap_add_i64(
	gint64          a,
	gint64          b,
	const gchar    *where
){
	gint64 r;

	if (G_UNLIKELY(__builtin_add_overflow(a, b, &r)))
		tlw_overflow_panic("+", a, b, where);
	return r;
}

static inline void
tlw_trap_add_to_i64(
	gint64         *x,
	gint64          b,
	const gchar    *where
){
	*x = tlw_trap_add_i64(*x, b, where);
}

static inline gint64
tlw_trap_sub_i64(
	gint64          a,
	gint64          b,
	const gchar    *where
){
	gint64 r;

	if (G_UNLIKELY(__builtin_sub_overflow(a, b, &r)))
		tlw_overflow_panic("-", a, b, where);
	return r;
}

static inline void
tlw_trap_sub_to_i64(
	gint64         *x,
	gint64          b,
	const gchar    *where
){
	*x = tlw_trap_sub_i64(*x, b, where);
}

static inline gint64
tlw_trap_mul_i64(
	gint64          a,
	gint64          b,
	const gchar    *where
){
	gint64 r;

	if (G_UNLIKELY(__builtin_mul_overflow(a, b, &r)))
		tlw_overflow_panic("*", a, b, where);
	return r;
}

static inline void
tlw_trap_mul_to_i64(
	gint64         *x,
	gint64          b,
	const gchar    *where
){
	*x = tlw_trap_mul_i64(*x, b, where);
}

#endif /* __GI_SCANNER__ */

G_END_DECLS

#endif /* TLW_MATH_H */
