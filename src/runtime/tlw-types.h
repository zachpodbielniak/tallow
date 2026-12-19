/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-types.h - scalar optional types (?T for scalar T).
 *
 * A pointer-typed ?T is a nullable pointer and needs no wrapper. A scalar
 * ?T lowers to a two-field struct: `has` says whether a value is present
 * and `val` holds it. One struct per scalar type, named after the Tallow
 * type: ?i64 is TlwOptI64, ?u8 is TlwOptU8, ?bool is TlwOptBool.
 */

#if !defined(TALLOW_RT_INSIDE) && !defined(TALLOW_RT_COMPILATION)
#error "Only <tallow-rt.h> can be included directly."
#endif

#ifndef TLW_TYPES_H
#define TLW_TYPES_H

#include <glib.h>

G_BEGIN_DECLS

#define TLW_DEFINE_OPT(Name, CType) \
	typedef struct { gboolean has; CType val; } Name

TLW_DEFINE_OPT(TlwOptI8, gint8);
TLW_DEFINE_OPT(TlwOptI16, gint16);
TLW_DEFINE_OPT(TlwOptI32, gint32);
TLW_DEFINE_OPT(TlwOptI64, gint64);
TLW_DEFINE_OPT(TlwOptU8, guint8);
TLW_DEFINE_OPT(TlwOptU16, guint16);
TLW_DEFINE_OPT(TlwOptU32, guint32);
TLW_DEFINE_OPT(TlwOptU64, guint64);
TLW_DEFINE_OPT(TlwOptInt, gint);
TLW_DEFINE_OPT(TlwOptF32, gfloat);
TLW_DEFINE_OPT(TlwOptF64, gdouble);
TLW_DEFINE_OPT(TlwOptBool, gboolean);

#ifndef __GI_SCANNER__
/* a `uuid` (0.39, tlw-uuid.h): 16 bytes by value */
__extension__ typedef unsigned __int128 TlwUuid;
TLW_DEFINE_OPT(TlwOptUuid, TlwUuid);
#endif

/*
 * TLW_SOME / TLW_NONE build an optional value of the given struct type as
 * an expression. gnu89 has no compound literals in strict mode, so these
 * go through tiny inline constructors.
 */
#define TLW_DEFINE_OPT_CTORS(Name, CType, lname) \
	static inline Name tlw_##lname##_some(CType v) { Name o; o.has = TRUE; o.val = v; return o; } \
	static inline Name tlw_##lname##_none(void) { Name o; o.has = FALSE; o.val = (CType)0; return o; }

TLW_DEFINE_OPT_CTORS(TlwOptI8, gint8, opt_i8)
TLW_DEFINE_OPT_CTORS(TlwOptI16, gint16, opt_i16)
TLW_DEFINE_OPT_CTORS(TlwOptI32, gint32, opt_i32)
TLW_DEFINE_OPT_CTORS(TlwOptI64, gint64, opt_i64)
TLW_DEFINE_OPT_CTORS(TlwOptU8, guint8, opt_u8)
TLW_DEFINE_OPT_CTORS(TlwOptU16, guint16, opt_u16)
TLW_DEFINE_OPT_CTORS(TlwOptU32, guint32, opt_u32)
TLW_DEFINE_OPT_CTORS(TlwOptU64, guint64, opt_u64)
TLW_DEFINE_OPT_CTORS(TlwOptInt, gint, opt_int)
TLW_DEFINE_OPT_CTORS(TlwOptF32, gfloat, opt_f32)
TLW_DEFINE_OPT_CTORS(TlwOptF64, gdouble, opt_f64)
TLW_DEFINE_OPT_CTORS(TlwOptBool, gboolean, opt_bool)
#ifndef __GI_SCANNER__
TLW_DEFINE_OPT_CTORS(TlwOptUuid, TlwUuid, opt_uuid)
#endif

G_END_DECLS

#endif /* TLW_TYPES_H */
