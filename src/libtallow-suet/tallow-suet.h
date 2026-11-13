/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tallow-suet.h - libtallow-suet: run Tallow on suet, the bytecode VM, in
 * process and sandboxed.
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 *
 * The library is written in Tallow (src/compiler/suet/api.tlw). Its API is
 * the generated tallow-suet-api.h (TallowSuet, TallowSuetValue,
 * TallowSuetError and every function Tallow declares) and the hand-written
 * tallow-suet-abi.h (TallowSuetHostFunc and the functions whose C
 * signatures Tallow cannot write), which this header includes.
 */

#ifndef TALLOW_SUET_H
#define TALLOW_SUET_H

#include "tallow-suet-api.h"
#include "tallow-suet-abi.h"

#endif /* TALLOW_SUET_H */
