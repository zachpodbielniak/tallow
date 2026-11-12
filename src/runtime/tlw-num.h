/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-num.h - arbitrary precision numbers behind `tallow.num` (tallow
 * 0.15): TlwBigInt (GMP mpz_t), TlwRational (GMP mpq_t, always in lowest
 * terms) and TlwBigFloat (MPFR, a binary precision per value, rounding
 * to nearest).
 *
 * The types are opaque, so this header needs neither gmp.h nor mpfr.h;
 * tlw-num.c is compiled into the runtime when both libraries are found
 * (TLW_HAVE_GMP), and a program using them links them through
 * `uses pkg "gmp"; uses pkg "mpfr";` in std/tallow/num.tlw.
 *
 * Every function returns a new value the caller owns, and never changes
 * its arguments. Division by zero panics, like integer division.
 */

#if !defined(TALLOW_RT_INSIDE) && !defined(TALLOW_RT_COMPILATION)
#error "Only <tallow-rt.h> can be included directly."
#endif

#ifndef TLW_NUM_H
#define TLW_NUM_H

#include <glib.h>
#include <glib-object.h>
#include "tlw-types.h"

G_BEGIN_DECLS

typedef struct _TlwBigInt TlwBigInt;
typedef struct _TlwRational TlwRational;
typedef struct _TlwBigFloat TlwBigFloat;

/* the three are boxed types (copy and free below), so they introspect */
#define TLW_TYPE_BIGINT (tlw_bigint_get_type())
#define TLW_TYPE_RATIONAL (tlw_rational_get_type())
#define TLW_TYPE_BIGFLOAT (tlw_bigfloat_get_type())

/**
 * tlw_bigint_get_type:
 *
 * Returns: the boxed #GType of #TlwBigInt
 */
GType tlw_bigint_get_type(void) G_GNUC_CONST;

/**
 * tlw_rational_get_type:
 *
 * Returns: the boxed #GType of #TlwRational
 */
GType tlw_rational_get_type(void) G_GNUC_CONST;

/**
 * tlw_bigfloat_get_type:
 *
 * Returns: the boxed #GType of #TlwBigFloat
 */
GType tlw_bigfloat_get_type(void) G_GNUC_CONST;

/* ---- BigInt ---- */

/**
 * tlw_bigint_free:
 * @x: (transfer full) (nullable): a big integer
 *
 * Frees @x. Accepts %NULL.
 */
void tlw_bigint_free(TlwBigInt *x);

/**
 * tlw_bigint_from_i64:
 * @v: a value
 *
 * Returns: (transfer full): @v as a big integer
 */
TlwBigInt *tlw_bigint_from_i64(gint64 v);

/**
 * tlw_bigint_parse:
 * @s: digits with an optional sign
 * @radix: 2 to 62, or 0 to read a 0x / 0b / 0 prefix
 *
 * Returns: (transfer full) (nullable): the number, %NULL when @s is not one
 */
TlwBigInt *tlw_bigint_parse(const gchar *s, gint64 radix);

TlwBigInt   *tlw_bigint_copy(const TlwBigInt *x);
TlwBigInt   *tlw_bigint_add(const TlwBigInt *a, const TlwBigInt *b);
TlwBigInt   *tlw_bigint_sub(const TlwBigInt *a, const TlwBigInt *b);
TlwBigInt   *tlw_bigint_mul(const TlwBigInt *a, const TlwBigInt *b);
/* truncating division and remainder, as `/` and `%` on i64 */
TlwBigInt   *tlw_bigint_div(const TlwBigInt *a, const TlwBigInt *b);
TlwBigInt   *tlw_bigint_rem(const TlwBigInt *a, const TlwBigInt *b);
/* floored division and the remainder with the divisor's sign */
TlwBigInt   *tlw_bigint_div_floor(const TlwBigInt *a, const TlwBigInt *b);
TlwBigInt   *tlw_bigint_mod_floor(const TlwBigInt *a, const TlwBigInt *b);
TlwBigInt   *tlw_bigint_neg(const TlwBigInt *a);
TlwBigInt   *tlw_bigint_abs(const TlwBigInt *a);
/* a ** exp; a negative exponent panics */
TlwBigInt   *tlw_bigint_pow(const TlwBigInt *a, gint64 exp);
/* (a ** exp) mod m, m > 0; a negative exp needs an inverse (else panics) */
TlwBigInt   *tlw_bigint_pow_mod(const TlwBigInt *a, const TlwBigInt *exp, const TlwBigInt *m);
TlwBigInt   *tlw_bigint_gcd(const TlwBigInt *a, const TlwBigInt *b);
TlwBigInt   *tlw_bigint_lcm(const TlwBigInt *a, const TlwBigInt *b);
/* the largest r with r * r <= a; a negative a panics */
TlwBigInt   *tlw_bigint_isqrt(const TlwBigInt *a);
TlwBigInt   *tlw_bigint_factorial(gint64 n);
TlwBigInt   *tlw_bigint_binomial(gint64 n, gint64 k);
/* -1, 0 or 1 */
gint64       tlw_bigint_cmp(const TlwBigInt *a, const TlwBigInt *b);
gboolean     tlw_bigint_eq(const TlwBigInt *a, const TlwBigInt *b);
gint64       tlw_bigint_sign(const TlwBigInt *a);
/* probably prime: GMP's Baillie-PSW plus @reps Miller-Rabin rounds */
gboolean     tlw_bigint_is_prime(const TlwBigInt *a, gint64 reps);
/* the number of bits in |a| (0 for 0) */
gint64       tlw_bigint_bit_len(const TlwBigInt *a);
/**
 * tlw_bigint_to_i64: (skip)
 * @a: a big integer
 *
 * Returns a scalar optional; for generated code, not introspection.
 *
 * Returns: @a, or none when it does not fit an i64
 */
TlwOptI64    tlw_bigint_to_i64(const TlwBigInt *a);
gdouble      tlw_bigint_to_f64(const TlwBigInt *a);
gchar       *tlw_bigint_to_str(const TlwBigInt *a);
gchar       *tlw_bigint_to_str_radix(const TlwBigInt *a, gint64 radix);

/* ---- Rational ---- */

void          tlw_rational_free(TlwRational *x);
/* n / d in lowest terms; d == 0 panics */
TlwRational  *tlw_rational_new(gint64 n, gint64 d);
TlwRational  *tlw_rational_from_bigints(const TlwBigInt *n, const TlwBigInt *d);
TlwRational  *tlw_rational_from_bigint(const TlwBigInt *n);
/* "n" or "n/d"; %NULL when not a rational or d is 0 */
TlwRational  *tlw_rational_parse(const gchar *s);
TlwRational  *tlw_rational_copy(const TlwRational *x);
TlwRational  *tlw_rational_add(const TlwRational *a, const TlwRational *b);
TlwRational  *tlw_rational_sub(const TlwRational *a, const TlwRational *b);
TlwRational  *tlw_rational_mul(const TlwRational *a, const TlwRational *b);
TlwRational  *tlw_rational_div(const TlwRational *a, const TlwRational *b);
TlwRational  *tlw_rational_neg(const TlwRational *a);
TlwRational  *tlw_rational_abs(const TlwRational *a);
TlwRational  *tlw_rational_inv(const TlwRational *a);
/* a ** exp; a negative exponent inverts */
TlwRational  *tlw_rational_pow(const TlwRational *a, gint64 exp);
gint64        tlw_rational_cmp(const TlwRational *a, const TlwRational *b);
gboolean      tlw_rational_eq(const TlwRational *a, const TlwRational *b);
gint64        tlw_rational_sign(const TlwRational *a);
TlwBigInt    *tlw_rational_num(const TlwRational *a);
TlwBigInt    *tlw_rational_den(const TlwRational *a);
/* the integer part rounded down */
TlwBigInt    *tlw_rational_floor(const TlwRational *a);
gdouble       tlw_rational_to_f64(const TlwRational *a);
gchar        *tlw_rational_to_str(const TlwRational *a);

/* ---- BigFloat ---- */

void          tlw_bigfloat_free(TlwBigFloat *x);
/* @prec is the significand precision in bits (at least 2) */
TlwBigFloat  *tlw_bigfloat_from_f64(gdouble v, gint64 prec);
TlwBigFloat  *tlw_bigfloat_from_bigint(const TlwBigInt *v, gint64 prec);
TlwBigFloat  *tlw_bigfloat_from_rational(const TlwRational *v, gint64 prec);
/* decimal (or 0x hexadecimal) text; %NULL when it is not a number */
TlwBigFloat  *tlw_bigfloat_parse(const gchar *s, gint64 prec);
TlwBigFloat  *tlw_bigfloat_pi(gint64 prec);
TlwBigFloat  *tlw_bigfloat_e(gint64 prec);
TlwBigFloat  *tlw_bigfloat_copy(const TlwBigFloat *x);
/* binary operations round to the larger precision of the two */
TlwBigFloat  *tlw_bigfloat_add(const TlwBigFloat *a, const TlwBigFloat *b);
TlwBigFloat  *tlw_bigfloat_sub(const TlwBigFloat *a, const TlwBigFloat *b);
TlwBigFloat  *tlw_bigfloat_mul(const TlwBigFloat *a, const TlwBigFloat *b);
TlwBigFloat  *tlw_bigfloat_div(const TlwBigFloat *a, const TlwBigFloat *b);
TlwBigFloat  *tlw_bigfloat_pow(const TlwBigFloat *a, const TlwBigFloat *b);
TlwBigFloat  *tlw_bigfloat_neg(const TlwBigFloat *a);
TlwBigFloat  *tlw_bigfloat_abs(const TlwBigFloat *a);
TlwBigFloat  *tlw_bigfloat_sqrt(const TlwBigFloat *a);
TlwBigFloat  *tlw_bigfloat_exp(const TlwBigFloat *a);
TlwBigFloat  *tlw_bigfloat_ln(const TlwBigFloat *a);
TlwBigFloat  *tlw_bigfloat_sin(const TlwBigFloat *a);
TlwBigFloat  *tlw_bigfloat_cos(const TlwBigFloat *a);
TlwBigFloat  *tlw_bigfloat_atan(const TlwBigFloat *a);
gint64        tlw_bigfloat_cmp(const TlwBigFloat *a, const TlwBigFloat *b);
gboolean      tlw_bigfloat_eq(const TlwBigFloat *a, const TlwBigFloat *b);
gint64        tlw_bigfloat_prec(const TlwBigFloat *a);
gdouble       tlw_bigfloat_to_f64(const TlwBigFloat *a);
/* @digits significant decimal digits, "1.2345e+02" style for large or
 * small magnitudes */
gchar        *tlw_bigfloat_to_str(const TlwBigFloat *a, gint64 digits);

G_END_DECLS

#endif /* TLW_NUM_H */
