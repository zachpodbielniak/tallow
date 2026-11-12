/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-num.c - BigInt, Rational and BigFloat on GMP and MPFR (tallow 0.15).
 *
 * Each value is a small heap struct holding one GMP/MPFR number, so it
 * travels as an ordinary owned pointer (`extern type` in std/tallow/num.tlw)
 * and is released by its *_free function. Operations allocate a fresh
 * result and leave their operands alone, which is what lets Tallow treat
 * them as pure functions on borrowed values.
 *
 * Built only when the runtime is configured with GMP and MPFR
 * (TLW_HAVE_GMP); otherwise this file compiles to nothing.
 */

#ifndef TALLOW_RT_COMPILATION
#define TALLOW_RT_COMPILATION
#endif
#include "tallow-rt.h"

#ifdef TLW_HAVE_GMP

#include <gmp.h>
#include <mpfr.h>
#include <string.h>

struct _TlwBigInt {
	mpz_t z;
};

struct _TlwRational {
	mpq_t q;
};

struct _TlwBigFloat {
	mpfr_t f;
};

G_DEFINE_AUTOPTR_CLEANUP_FUNC(TlwBigInt, tlw_bigint_free)

G_DEFINE_BOXED_TYPE(TlwBigInt, tlw_bigint, tlw_bigint_copy, tlw_bigint_free)
G_DEFINE_BOXED_TYPE(TlwRational, tlw_rational, tlw_rational_copy, tlw_rational_free)
G_DEFINE_BOXED_TYPE(TlwBigFloat, tlw_bigfloat, tlw_bigfloat_copy, tlw_bigfloat_free)

/* ---- BigInt ---- */

/* a new zero-valued big integer */
static TlwBigInt *
bigint_alloc(
	void
){
	TlwBigInt *x;

	x = g_new(TlwBigInt, 1);
	mpz_init(x->z);
	return x;
}

void
tlw_bigint_free(
	TlwBigInt    *x
){
	if (x == NULL)
		return;
	mpz_clear(x->z);
	g_free(x);
}

TlwBigInt *
tlw_bigint_from_i64(
	gint64    v
){
	TlwBigInt *x;
	gchar buf[32];

	/* mpz_set_si takes a long; go through text so any gint64 fits even
	 * where long is 32 bits */
	x = bigint_alloc();
	if (sizeof(long) >= sizeof(gint64)) {
		mpz_set_si(x->z, (long)v);
	} else {
		g_snprintf(buf, sizeof(buf), "%" G_GINT64_FORMAT, v);
		mpz_set_str(x->z, buf, 10);
	}
	return x;
}

TlwBigInt *
tlw_bigint_parse(
	const gchar    *s,
	gint64          radix
){
	TlwBigInt *x;
	const gchar *p;

	if (s == NULL || radix == 1 || radix < 0 || radix > 62)
		return NULL;
	/* GMP accepts a leading '-' but not '+'; skip a '+' */
	p = s;
	if (*p == '+')
		p++;
	x = bigint_alloc();
	if (*p == '\0' || mpz_set_str(x->z, p, (int)radix) != 0) {
		tlw_bigint_free(x);
		return NULL;
	}
	return x;
}

TlwBigInt *
tlw_bigint_copy(
	const TlwBigInt    *x
){
	TlwBigInt *r;

	r = bigint_alloc();
	mpz_set(r->z, x->z);
	return r;
}

TlwBigInt *
tlw_bigint_add(
	const TlwBigInt    *a,
	const TlwBigInt    *b
){
	TlwBigInt *r;

	r = bigint_alloc();
	mpz_add(r->z, a->z, b->z);
	return r;
}

TlwBigInt *
tlw_bigint_sub(
	const TlwBigInt    *a,
	const TlwBigInt    *b
){
	TlwBigInt *r;

	r = bigint_alloc();
	mpz_sub(r->z, a->z, b->z);
	return r;
}

TlwBigInt *
tlw_bigint_mul(
	const TlwBigInt    *a,
	const TlwBigInt    *b
){
	TlwBigInt *r;

	r = bigint_alloc();
	mpz_mul(r->z, a->z, b->z);
	return r;
}

/* panic on a zero divisor, as integer division does */
static void
check_divisor(
	const TlwBigInt    *b
){
	if (mpz_sgn(b->z) == 0)
		tlw_panic("division by zero");
}

TlwBigInt *
tlw_bigint_div(
	const TlwBigInt    *a,
	const TlwBigInt    *b
){
	TlwBigInt *r;

	check_divisor(b);
	r = bigint_alloc();
	mpz_tdiv_q(r->z, a->z, b->z);
	return r;
}

TlwBigInt *
tlw_bigint_rem(
	const TlwBigInt    *a,
	const TlwBigInt    *b
){
	TlwBigInt *r;

	check_divisor(b);
	r = bigint_alloc();
	mpz_tdiv_r(r->z, a->z, b->z);
	return r;
}

TlwBigInt *
tlw_bigint_div_floor(
	const TlwBigInt    *a,
	const TlwBigInt    *b
){
	TlwBigInt *r;

	check_divisor(b);
	r = bigint_alloc();
	mpz_fdiv_q(r->z, a->z, b->z);
	return r;
}

TlwBigInt *
tlw_bigint_mod_floor(
	const TlwBigInt    *a,
	const TlwBigInt    *b
){
	TlwBigInt *r;

	check_divisor(b);
	r = bigint_alloc();
	mpz_fdiv_r(r->z, a->z, b->z);
	return r;
}

TlwBigInt *
tlw_bigint_neg(
	const TlwBigInt    *a
){
	TlwBigInt *r;

	r = bigint_alloc();
	mpz_neg(r->z, a->z);
	return r;
}

TlwBigInt *
tlw_bigint_abs(
	const TlwBigInt    *a
){
	TlwBigInt *r;

	r = bigint_alloc();
	mpz_abs(r->z, a->z);
	return r;
}

TlwBigInt *
tlw_bigint_pow(
	const TlwBigInt    *a,
	gint64              exp
){
	TlwBigInt *r;

	if (exp < 0)
		tlw_panic("negative exponent in an integer `**`");
	r = bigint_alloc();
	mpz_pow_ui(r->z, a->z, (unsigned long)exp);
	return r;
}

TlwBigInt *
tlw_bigint_pow_mod(
	const TlwBigInt    *a,
	const TlwBigInt    *exp,
	const TlwBigInt    *m
){
	TlwBigInt *r;
	mpz_t inv;

	if (mpz_sgn(m->z) <= 0)
		tlw_panic("pow_mod needs a positive modulus");
	/* mpz_powm itself fails (undefined) on a negative exponent without
	 * an inverse; check first so the panic is ours */
	if (mpz_sgn(exp->z) < 0) {
		mpz_init(inv);
		if (mpz_invert(inv, a->z, m->z) == 0) {
			mpz_clear(inv);
			tlw_panic("pow_mod: the base has no inverse modulo m");
		}
		mpz_clear(inv);
	}
	r = bigint_alloc();
	mpz_powm(r->z, a->z, exp->z, m->z);
	return r;
}

TlwBigInt *
tlw_bigint_gcd(
	const TlwBigInt    *a,
	const TlwBigInt    *b
){
	TlwBigInt *r;

	r = bigint_alloc();
	mpz_gcd(r->z, a->z, b->z);
	return r;
}

TlwBigInt *
tlw_bigint_lcm(
	const TlwBigInt    *a,
	const TlwBigInt    *b
){
	TlwBigInt *r;

	r = bigint_alloc();
	mpz_lcm(r->z, a->z, b->z);
	return r;
}

TlwBigInt *
tlw_bigint_isqrt(
	const TlwBigInt    *a
){
	TlwBigInt *r;

	if (mpz_sgn(a->z) < 0)
		tlw_panic("square root of a negative integer");
	r = bigint_alloc();
	mpz_sqrt(r->z, a->z);
	return r;
}

TlwBigInt *
tlw_bigint_factorial(
	gint64    n
){
	TlwBigInt *r;

	if (n < 0)
		tlw_panic("factorial of a negative number");
	r = bigint_alloc();
	mpz_fac_ui(r->z, (unsigned long)n);
	return r;
}

TlwBigInt *
tlw_bigint_binomial(
	gint64    n,
	gint64    k
){
	TlwBigInt *r;

	r = bigint_alloc();
	if (k < 0) {
		mpz_set_ui(r->z, 0);
		return r;
	}
	/* mpz_bin_ui takes a signed top (C(-n, k) is defined) */
	mpz_set_si(r->z, (long)n);
	mpz_bin_ui(r->z, r->z, (unsigned long)k);
	return r;
}

/* collapse a comparison result to -1, 0 or 1 */
static gint64
sign_of(
	int    c
){
	return c < 0 ? -1 : (c > 0 ? 1 : 0);
}

gint64
tlw_bigint_cmp(
	const TlwBigInt    *a,
	const TlwBigInt    *b
){
	return sign_of(mpz_cmp(a->z, b->z));
}

gboolean
tlw_bigint_eq(
	const TlwBigInt    *a,
	const TlwBigInt    *b
){
	return mpz_cmp(a->z, b->z) == 0 ? TRUE : FALSE;
}

gint64
tlw_bigint_sign(
	const TlwBigInt    *a
){
	return sign_of(mpz_sgn(a->z));
}

gboolean
tlw_bigint_is_prime(
	const TlwBigInt    *a,
	gint64              reps
){
	if (reps < 1)
		reps = 1;
	return mpz_probab_prime_p(a->z, (int)reps) > 0 ? TRUE : FALSE;
}

gint64
tlw_bigint_bit_len(
	const TlwBigInt    *a
){
	if (mpz_sgn(a->z) == 0)
		return 0;
	return (gint64)mpz_sizeinbase(a->z, 2);
}

TlwOptI64
tlw_bigint_to_i64(
	const TlwBigInt    *a
){
	TlwOptI64 o;
	g_autofree gchar *s = NULL;

	o.has = FALSE;
	o.val = 0;
	/* 63 bits of magnitude fit, and so does -2^63 */
	if (mpz_sizeinbase(a->z, 2) > 64)
		return o;
	s = mpz_get_str(NULL, 10, a->z);
	if (!g_ascii_string_to_signed(s, 10, G_MININT64, G_MAXINT64, &o.val, NULL)) {
		o.val = 0;
		return o;
	}
	o.has = TRUE;
	return o;
}

gdouble
tlw_bigint_to_f64(
	const TlwBigInt    *a
){
	return mpz_get_d(a->z);
}

/* GMP strings come from its allocator; hand back a g_malloc copy */
static gchar *
gmp_string(
	char    *s
){
	gchar *r;
	void (*gmp_free)(void *, size_t);

	r = g_strdup(s);
	mp_get_memory_functions(NULL, NULL, &gmp_free);
	gmp_free(s, strlen(s) + 1);
	return r;
}

gchar *
tlw_bigint_to_str(
	const TlwBigInt    *a
){
	return gmp_string(mpz_get_str(NULL, 10, a->z));
}

gchar *
tlw_bigint_to_str_radix(
	const TlwBigInt    *a,
	gint64              radix
){
	if (radix < 2 || radix > 62)
		tlw_panic("to_str_radix needs a radix from 2 to 62");
	return gmp_string(mpz_get_str(NULL, (int)radix, a->z));
}

/* ---- Rational ---- */

static TlwRational *
rational_alloc(
	void
){
	TlwRational *x;

	x = g_new(TlwRational, 1);
	mpq_init(x->q);
	return x;
}

void
tlw_rational_free(
	TlwRational    *x
){
	if (x == NULL)
		return;
	mpq_clear(x->q);
	g_free(x);
}

TlwRational *
tlw_rational_new(
	gint64    n,
	gint64    d
){
	g_autoptr(TlwBigInt) bn = NULL;
	g_autoptr(TlwBigInt) bd = NULL;

	if (d == 0)
		tlw_panic("rational with a zero denominator");
	bn = tlw_bigint_from_i64(n);
	bd = tlw_bigint_from_i64(d);
	return tlw_rational_from_bigints(bn, bd);
}

TlwRational *
tlw_rational_from_bigints(
	const TlwBigInt    *n,
	const TlwBigInt    *d
){
	TlwRational *r;

	if (mpz_sgn(d->z) == 0)
		tlw_panic("rational with a zero denominator");
	/* set both parts, then reduce (and move the sign to the numerator) */
	r = rational_alloc();
	mpz_set(mpq_numref(r->q), n->z);
	mpz_set(mpq_denref(r->q), d->z);
	mpq_canonicalize(r->q);
	return r;
}

TlwRational *
tlw_rational_from_bigint(
	const TlwBigInt    *n
){
	TlwRational *r;

	r = rational_alloc();
	mpq_set_z(r->q, n->z);
	return r;
}

TlwRational *
tlw_rational_parse(
	const gchar    *s
){
	TlwRational *r;
	const gchar *p;

	if (s == NULL)
		return NULL;
	p = s;
	if (*p == '+')
		p++;
	r = rational_alloc();
	if (*p == '\0' || mpq_set_str(r->q, p, 10) != 0 || mpz_sgn(mpq_denref(r->q)) == 0) {
		/* a zero denominator must not reach canonicalize */
		mpz_set_ui(mpq_denref(r->q), 1);
		tlw_rational_free(r);
		return NULL;
	}
	mpq_canonicalize(r->q);
	return r;
}

TlwRational *
tlw_rational_copy(
	const TlwRational    *x
){
	TlwRational *r;

	r = rational_alloc();
	mpq_set(r->q, x->q);
	return r;
}

TlwRational *
tlw_rational_add(
	const TlwRational    *a,
	const TlwRational    *b
){
	TlwRational *r;

	r = rational_alloc();
	mpq_add(r->q, a->q, b->q);
	return r;
}

TlwRational *
tlw_rational_sub(
	const TlwRational    *a,
	const TlwRational    *b
){
	TlwRational *r;

	r = rational_alloc();
	mpq_sub(r->q, a->q, b->q);
	return r;
}

TlwRational *
tlw_rational_mul(
	const TlwRational    *a,
	const TlwRational    *b
){
	TlwRational *r;

	r = rational_alloc();
	mpq_mul(r->q, a->q, b->q);
	return r;
}

TlwRational *
tlw_rational_div(
	const TlwRational    *a,
	const TlwRational    *b
){
	TlwRational *r;

	if (mpq_sgn(b->q) == 0)
		tlw_panic("division by zero");
	r = rational_alloc();
	mpq_div(r->q, a->q, b->q);
	return r;
}

TlwRational *
tlw_rational_neg(
	const TlwRational    *a
){
	TlwRational *r;

	r = rational_alloc();
	mpq_neg(r->q, a->q);
	return r;
}

TlwRational *
tlw_rational_abs(
	const TlwRational    *a
){
	TlwRational *r;

	r = rational_alloc();
	mpq_abs(r->q, a->q);
	return r;
}

TlwRational *
tlw_rational_inv(
	const TlwRational    *a
){
	TlwRational *r;

	if (mpq_sgn(a->q) == 0)
		tlw_panic("division by zero");
	r = rational_alloc();
	mpq_inv(r->q, a->q);
	return r;
}

TlwRational *
tlw_rational_pow(
	const TlwRational    *a,
	gint64                exp
){
	TlwRational *r;
	gint64 e;

	/* power numerator and denominator separately (already coprime, so
	 * the result stays in lowest terms), inverting for exp < 0 */
	e = exp < 0 ? -exp : exp;
	if (exp < 0 && mpq_sgn(a->q) == 0)
		tlw_panic("division by zero");
	r = rational_alloc();
	mpz_pow_ui(mpq_numref(r->q), mpq_numref(a->q), (unsigned long)e);
	mpz_pow_ui(mpq_denref(r->q), mpq_denref(a->q), (unsigned long)e);
	if (exp < 0)
		mpq_inv(r->q, r->q);
	return r;
}

gint64
tlw_rational_cmp(
	const TlwRational    *a,
	const TlwRational    *b
){
	return sign_of(mpq_cmp(a->q, b->q));
}

gboolean
tlw_rational_eq(
	const TlwRational    *a,
	const TlwRational    *b
){
	return mpq_equal(a->q, b->q) ? TRUE : FALSE;
}

gint64
tlw_rational_sign(
	const TlwRational    *a
){
	return sign_of(mpq_sgn(a->q));
}

TlwBigInt *
tlw_rational_num(
	const TlwRational    *a
){
	TlwBigInt *r;

	r = bigint_alloc();
	mpz_set(r->z, mpq_numref(a->q));
	return r;
}

TlwBigInt *
tlw_rational_den(
	const TlwRational    *a
){
	TlwBigInt *r;

	r = bigint_alloc();
	mpz_set(r->z, mpq_denref(a->q));
	return r;
}

TlwBigInt *
tlw_rational_floor(
	const TlwRational    *a
){
	TlwBigInt *r;

	r = bigint_alloc();
	mpz_fdiv_q(r->z, mpq_numref(a->q), mpq_denref(a->q));
	return r;
}

gdouble
tlw_rational_to_f64(
	const TlwRational    *a
){
	return mpq_get_d(a->q);
}

gchar *
tlw_rational_to_str(
	const TlwRational    *a
){
	return gmp_string(mpq_get_str(NULL, 10, a->q));
}

/* ---- BigFloat ---- */

/* a new BigFloat of @prec bits (clamped to MPFR's range) */
static TlwBigFloat *
bigfloat_alloc(
	gint64    prec
){
	TlwBigFloat *x;

	if (prec < MPFR_PREC_MIN)
		prec = MPFR_PREC_MIN;
	if (prec > 1 << 24)
		tlw_panic("BigFloat precision above 16777216 bits");
	x = g_new(TlwBigFloat, 1);
	mpfr_init2(x->f, (mpfr_prec_t)prec);
	return x;
}

/* the precision a binary operation rounds to */
static gint64
prec2(
	const TlwBigFloat    *a,
	const TlwBigFloat    *b
){
	mpfr_prec_t pa;
	mpfr_prec_t pb;

	pa = mpfr_get_prec(a->f);
	pb = mpfr_get_prec(b->f);
	return (gint64)(pa > pb ? pa : pb);
}

void
tlw_bigfloat_free(
	TlwBigFloat    *x
){
	if (x == NULL)
		return;
	mpfr_clear(x->f);
	g_free(x);
}

TlwBigFloat *
tlw_bigfloat_from_f64(
	gdouble    v,
	gint64     prec
){
	TlwBigFloat *r;

	r = bigfloat_alloc(prec);
	mpfr_set_d(r->f, v, MPFR_RNDN);
	return r;
}

TlwBigFloat *
tlw_bigfloat_from_bigint(
	const TlwBigInt    *v,
	gint64              prec
){
	TlwBigFloat *r;

	r = bigfloat_alloc(prec);
	mpfr_set_z(r->f, v->z, MPFR_RNDN);
	return r;
}

TlwBigFloat *
tlw_bigfloat_from_rational(
	const TlwRational    *v,
	gint64                prec
){
	TlwBigFloat *r;

	r = bigfloat_alloc(prec);
	mpfr_set_q(r->f, v->q, MPFR_RNDN);
	return r;
}

TlwBigFloat *
tlw_bigfloat_parse(
	const gchar    *s,
	gint64          prec
){
	TlwBigFloat *r;
	char *end;

	if (s == NULL || *s == '\0')
		return NULL;
	/* the whole string must be the number */
	r = bigfloat_alloc(prec);
	end = NULL;
	mpfr_strtofr(r->f, s, &end, 0, MPFR_RNDN);
	if (end == s || *end != '\0') {
		tlw_bigfloat_free(r);
		return NULL;
	}
	return r;
}

TlwBigFloat *
tlw_bigfloat_pi(
	gint64    prec
){
	TlwBigFloat *r;

	r = bigfloat_alloc(prec);
	mpfr_const_pi(r->f, MPFR_RNDN);
	return r;
}

TlwBigFloat *
tlw_bigfloat_e(
	gint64    prec
){
	TlwBigFloat *r;

	r = bigfloat_alloc(prec);
	mpfr_set_ui(r->f, 1, MPFR_RNDN);
	mpfr_exp(r->f, r->f, MPFR_RNDN);
	return r;
}

TlwBigFloat *
tlw_bigfloat_copy(
	const TlwBigFloat    *x
){
	TlwBigFloat *r;

	r = bigfloat_alloc((gint64)mpfr_get_prec(x->f));
	mpfr_set(r->f, x->f, MPFR_RNDN);
	return r;
}

/* the body every binary operation shares */
#define TLW_BIGFLOAT_BINARY(name, op) \
TlwBigFloat * \
name( \
	const TlwBigFloat    *a, \
	const TlwBigFloat    *b \
){ \
	TlwBigFloat *r; \
 \
	r = bigfloat_alloc(prec2(a, b)); \
	op(r->f, a->f, b->f, MPFR_RNDN); \
	return r; \
}

TLW_BIGFLOAT_BINARY(tlw_bigfloat_add, mpfr_add)
TLW_BIGFLOAT_BINARY(tlw_bigfloat_sub, mpfr_sub)
TLW_BIGFLOAT_BINARY(tlw_bigfloat_mul, mpfr_mul)
TLW_BIGFLOAT_BINARY(tlw_bigfloat_pow, mpfr_pow)

TlwBigFloat *
tlw_bigfloat_div(
	const TlwBigFloat    *a,
	const TlwBigFloat    *b
){
	TlwBigFloat *r;

	if (mpfr_zero_p(b->f))
		tlw_panic("division by zero");
	r = bigfloat_alloc(prec2(a, b));
	mpfr_div(r->f, a->f, b->f, MPFR_RNDN);
	return r;
}

/* the body every unary operation shares (result at the operand's precision) */
#define TLW_BIGFLOAT_UNARY(name, op) \
TlwBigFloat * \
name( \
	const TlwBigFloat    *a \
){ \
	TlwBigFloat *r; \
 \
	r = bigfloat_alloc((gint64)mpfr_get_prec(a->f)); \
	op(r->f, a->f, MPFR_RNDN); \
	return r; \
}

TLW_BIGFLOAT_UNARY(tlw_bigfloat_neg, mpfr_neg)
TLW_BIGFLOAT_UNARY(tlw_bigfloat_abs, mpfr_abs)
TLW_BIGFLOAT_UNARY(tlw_bigfloat_sqrt, mpfr_sqrt)
TLW_BIGFLOAT_UNARY(tlw_bigfloat_exp, mpfr_exp)
TLW_BIGFLOAT_UNARY(tlw_bigfloat_ln, mpfr_log)
TLW_BIGFLOAT_UNARY(tlw_bigfloat_sin, mpfr_sin)
TLW_BIGFLOAT_UNARY(tlw_bigfloat_cos, mpfr_cos)
TLW_BIGFLOAT_UNARY(tlw_bigfloat_atan, mpfr_atan)

gint64
tlw_bigfloat_cmp(
	const TlwBigFloat    *a,
	const TlwBigFloat    *b
){
	return sign_of(mpfr_cmp(a->f, b->f));
}

gboolean
tlw_bigfloat_eq(
	const TlwBigFloat    *a,
	const TlwBigFloat    *b
){
	return mpfr_equal_p(a->f, b->f) ? TRUE : FALSE;
}

gint64
tlw_bigfloat_prec(
	const TlwBigFloat    *a
){
	return (gint64)mpfr_get_prec(a->f);
}

gdouble
tlw_bigfloat_to_f64(
	const TlwBigFloat    *a
){
	return mpfr_get_d(a->f, MPFR_RNDN);
}

gchar *
tlw_bigfloat_to_str(
	const TlwBigFloat    *a,
	gint64                digits
){
	gchar *r;
	char *s;
	int n;

	if (digits < 1)
		digits = 1;
	if (digits > 100000)
		digits = 100000;
	/* %.*Rg: the shortest of fixed or exponent form, like printf's %g */
	s = NULL;
	n = mpfr_asprintf(&s, "%.*Rg", (int)digits, a->f);
	if (n < 0 || s == NULL)
		tlw_panic("out of memory formatting a BigFloat");
	r = g_strdup(s);
	mpfr_free_str(s);
	return r;
}

#endif /* TLW_HAVE_GMP */
