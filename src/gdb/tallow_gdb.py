# SPDX-License-Identifier: AGPL-3.0-or-later
#
# tallow_gdb.py - gdb pretty-printers for the C that Tallow programs become.
#
# gdb's extension language is Python, so this is the one Python file in
# tallow; it uses gdb's API and the standard library only. It is embedded
# into libtallow-rt (the .debug_gdb_scripts section of src/runtime/tlw-gdb.c),
# so gdb loads it for every Tallow program once the program is on the
# auto-load safe path, and it is installed as
# $(DATADIR)/tallow/gdb/tallow_gdb.py for `source`. docs/compiler/debugging.org
# describes what each printer shows.
#
#   sum types       `Rect {w = 2, h = 3}` from the tag + union layout
#   tuples          `(7, "seven")` for TlwTupleN
#   options         `some(4)` / `none` for TlwOpt* and generated *Opt
#   closures        `<lambda at p.tlw:32>` with the captures as children
#   BigInt          the decimal value of the GMP integer
#   Rational        `n/d`
#   BigFloat        the MPFR value to its precision
#
# The printers read memory only: they never call a function in the
# inferior, so they work on core files and stopped threads alike.

from __future__ import annotations

import re
from decimal import Decimal, localcontext
from typing import Iterator, Optional

import gdb
import gdb.printing

# GMP / MPFR limb width: `unsigned long` on every LP64 target tallow builds for
LIMB_BITS: int = 64
LIMB_BYTES: int = 8

# MPFR's special exponents (LONG_MIN + 1, + 2, + 3)
MPFR_EXP_ZERO: int = -(2 ** 63) + 1
MPFR_EXP_NAN: int = -(2 ** 63) + 2
MPFR_EXP_INF: int = -(2 ** 63) + 3

TUPLE_RE: re.Pattern[str] = re.compile(r"^TlwTuple\d+$")
LAMBDA_RE: re.Pattern[str] = re.compile(r"^(.*_lambda\d+)_$")


def strip_typedefs_name(t: gdb.Type) -> Optional[str]:
    """The name of a type before typedefs are stripped, or its tag."""
    if t.name is not None:
        return t.name
    return t.tag


def read_word(addr: int, size: int, signed: bool) -> int:
    """Read one little- or big-endian integer of `size` bytes."""
    mem: bytes = bytes(gdb.selected_inferior().read_memory(addr, size))
    order: str = "little"
    if gdb.execute("show endian", to_string=True).find("big") >= 0:
        order = "big"
    return int.from_bytes(mem, order, signed=signed)


def read_mpz(addr: int) -> int:
    """The value of the mpz_t (int alloc; int size; limb *d) at `addr`."""
    size: int = read_word(addr + 4, 4, True)
    limbs: int = read_word(addr + 8, 8, False)
    n: int = abs(size)
    value: int = 0
    if n > 0 and limbs != 0:
        mem: bytes = bytes(gdb.selected_inferior().read_memory(limbs, n * LIMB_BYTES))
        i: int
        for i in range(n - 1, -1, -1):
            limb: int = int.from_bytes(mem[i * LIMB_BYTES:(i + 1) * LIMB_BYTES], "little")
            value = (value << LIMB_BITS) | limb
    if size < 0:
        return -value
    return value


def format_mpfr(addr: int) -> str:
    """The value of the mpfr_t (long prec; int sign; long exp; limb *d)."""
    prec: int = read_word(addr, 8, True)
    sign: int = read_word(addr + 8, 4, True)
    exp: int = read_word(addr + 16, 8, True)
    limbs: int = read_word(addr + 24, 8, False)
    if exp == MPFR_EXP_NAN:
        return "nan"
    if exp == MPFR_EXP_INF:
        if sign < 0:
            return "-inf"
        return "inf"
    if exp == MPFR_EXP_ZERO:
        if sign < 0:
            return "-0"
        return "0"
    n: int = (prec + LIMB_BITS - 1) // LIMB_BITS
    mem: bytes = bytes(gdb.selected_inferior().read_memory(limbs, n * LIMB_BYTES))
    mant: int = 0
    i: int
    for i in range(n - 1, -1, -1):
        mant = (mant << LIMB_BITS) | int.from_bytes(mem[i * LIMB_BYTES:(i + 1) * LIMB_BYTES], "little")
    shift: int = exp - n * LIMB_BITS
    digits: int = max(int(prec * 0.30103) + 1, 1)
    text: str
    with localcontext() as ctx:
        ctx.prec = digits
        v: Decimal = Decimal(mant)
        if shift >= 0:
            v = v * (Decimal(2) ** shift)
        else:
            v = v / (Decimal(2) ** (-shift))
        text = format(+v, "g")
    if sign < 0:
        return "-" + text
    return text


def pascal(snake: str) -> str:
    """named_thing -> NamedThing (a variant name from its C member)."""
    return "".join(p[:1].upper() + p[1:] for p in snake.split("_") if p != "")


def sum_layout(t: gdb.Type) -> bool:
    """A Tallow sum struct: `{ XTag tag; union { struct {..} v; .. } u; }`."""
    if t.code != gdb.TYPE_CODE_STRUCT:
        return False
    fields: list[gdb.Field] = t.fields()
    if len(fields) != 2 or fields[0].name != "tag" or fields[1].name != "u":
        return False
    tag_t: gdb.Type = fields[0].type.strip_typedefs()
    return tag_t.code == gdb.TYPE_CODE_ENUM and fields[1].type.strip_typedefs().code == gdb.TYPE_CODE_UNION


class SumPrinter(object):
    """A sum type value: the active variant and its fields."""

    def __init__(self, val: gdb.Value) -> None:
        self.val: gdb.Value = val
        self.variant: str = "?"
        self.member: Optional[str] = None
        tag: gdb.Value = val["tag"]
        tag_t: gdb.Type = tag.type.strip_typedefs()
        tag_int: int = int(tag)
        tag_name: str = ""
        f: gdb.Field
        for f in tag_t.fields():
            if f.enumval == tag_int:
                tag_name = f.name
        members: list[str] = [m.name for m in val["u"].type.strip_typedefs().fields() if m.name is not None]
        # the tags' common prefix comes from any tag with a union member
        prefix: str = ""
        for f in tag_t.fields():
            m: str
            for m in members:
                if f.name.endswith("_" + m.upper().rstrip("_")):
                    prefix = f.name[:len(f.name) - len(m.upper().rstrip("_"))]
                    break
            if prefix != "":
                break
        for m in members:
            if tag_name == prefix + m.upper().rstrip("_"):
                self.member = m
        rest: str = tag_name
        if prefix != "" and tag_name.startswith(prefix):
            rest = tag_name[len(prefix):]
        self.variant = pascal(rest.lower())
        if tag_name == "":
            self.variant = "<tag %d>" % tag_int

    def to_string(self) -> str:
        return self.variant

    def children(self) -> Iterator[tuple[str, gdb.Value]]:
        if self.member is None:
            return
        part: gdb.Value = self.val["u"][self.member]
        f: gdb.Field
        for f in part.type.strip_typedefs().fields():
            yield (f.name.rstrip("_"), part[f.name])


class TuplePrinter(object):
    """A tuple: `(a, b, ..)` with its elements as children 0, 1, .."""

    def __init__(self, val: gdb.Value) -> None:
        self.val: gdb.Value = val

    def to_string(self) -> str:
        parts: list[str] = []
        f: gdb.Field
        for f in self.val.type.strip_typedefs().fields():
            parts.append(str(self.val[f.name]))
        if len(parts) == 1:
            return "(" + parts[0] + ",)"
        return "(" + ", ".join(parts) + ")"

    def children(self) -> Iterator[tuple[str, gdb.Value]]:
        f: gdb.Field
        for f in self.val.type.strip_typedefs().fields():
            yield (f.name.lstrip("f"), self.val[f.name])


class OptPrinter(object):
    """A scalar option `{ has; val }`: `some(v)` or `none`."""

    def __init__(self, val: gdb.Value) -> None:
        self.val: gdb.Value = val

    def to_string(self) -> str:
        if int(self.val["has"]) == 0:
            return "none"
        return "some(%s)" % str(self.val["val"])


def closure_place(fn_addr: int) -> tuple[str, str, int]:
    """The C name, source file and line of the code of a closure."""
    block: Optional[gdb.Block] = None
    try:
        block = gdb.block_for_pc(fn_addr)
    except RuntimeError:
        block = None
    while block is not None and block.function is None:
        block = block.superblock
    if block is None or block.function is None:
        return ("0x%x" % fn_addr, "", 0)
    sym: gdb.Symbol = block.function
    path: str = ""
    if sym.symtab is not None:
        path = sym.symtab.filename
    return (sym.name, path, sym.line)


class ClosurePrinter(object):
    """A function value (TlwClosure): where its code is and its captures."""

    def __init__(self, val: gdb.Value) -> None:
        self.val: gdb.Value = val
        self.name: str
        self.path: str
        self.line: int
        self.name, self.path, self.line = closure_place(int(val["fn"]))

    def to_string(self) -> str:
        where: str = ""
        if self.path != "":
            where = " at %s:%d" % (self.path.split("/")[-1], self.line)
        m: Optional[re.Match[str]] = LAMBDA_RE.match(self.name)
        if m is not None:
            return "<lambda%s>" % where
        return "<fn %s%s>" % (self.name, where)

    def children(self) -> Iterator[tuple[str, gdb.Value]]:
        m: Optional[re.Match[str]] = LAMBDA_RE.match(self.name)
        env: int = int(self.val["env"])
        if m is None or env == 0:
            return
        try:
            env_t: gdb.Type = gdb.lookup_type(pascal(m.group(1)) + "Env")
        except gdb.error:
            return
        cap: gdb.Value = self.val["env"].cast(env_t.pointer()).dereference()
        f: gdb.Field
        for f in env_t.strip_typedefs().fields():
            yield (f.name, cap[f.name])


class BigIntPrinter(object):
    """A TlwBigInt (GMP mpz_t): its decimal value."""

    def __init__(self, addr: int) -> None:
        self.addr: int = addr

    def to_string(self) -> str:
        return str(read_mpz(self.addr))


class RationalPrinter(object):
    """A TlwRational (GMP mpq_t, in lowest terms): `n/d`."""

    def __init__(self, addr: int) -> None:
        self.addr: int = addr

    def to_string(self) -> str:
        num: int = read_mpz(self.addr)
        den: int = read_mpz(self.addr + 16)
        if den == 1:
            return str(num)
        return "%d/%d" % (num, den)


class BigFloatPrinter(object):
    """A TlwBigFloat (MPFR mpfr_t): its value to its precision."""

    def __init__(self, addr: int) -> None:
        self.addr: int = addr

    def to_string(self) -> str:
        return format_mpfr(self.addr)


NUM_PRINTERS: dict[str, type] = {
    "_TlwBigInt": BigIntPrinter,
    "_TlwRational": RationalPrinter,
    "_TlwBigFloat": BigFloatPrinter,
}


def lookup_struct(val: gdb.Value) -> Optional[object]:
    """A printer for a struct value, or None."""
    t: gdb.Type = val.type
    name: Optional[str] = strip_typedefs_name(t)
    st: gdb.Type = t.strip_typedefs()
    if st.code != gdb.TYPE_CODE_STRUCT:
        return None
    if name is not None and TUPLE_RE.match(name) is not None:
        return TuplePrinter(val)
    if st.tag == "_TlwClosure" or name == "TlwClosure":
        return ClosurePrinter(val)
    if sum_layout(st):
        return SumPrinter(val)
    names: list[Optional[str]] = [f.name for f in st.fields()]
    if names == ["has", "val"] and name is not None and (name.startswith("TlwOpt") or name.endswith("Opt")):
        return OptPrinter(val)
    return None


def lookup_pointer(val: gdb.Value) -> Optional[object]:
    """A printer for a pointer to a Tallow value (sums, closures, numbers)."""
    target: gdb.Type = val.type.strip_typedefs().target()
    st: gdb.Type = target.strip_typedefs()
    addr: int = int(val)
    tag: Optional[str] = st.tag
    if tag is None:
        tag = strip_typedefs_name(target)
    if tag in NUM_PRINTERS and addr != 0:
        return NUM_PRINTERS[tag](addr)
    if addr == 0 or st.code != gdb.TYPE_CODE_STRUCT:
        return None
    if tag == "_TlwClosure" or sum_layout(st):
        return lookup_struct(val.dereference())
    return None


class TallowPrinter(gdb.printing.PrettyPrinter):
    """The `tallow` pretty-printer: one lookup over every Tallow layout."""

    def __init__(self) -> None:
        super(TallowPrinter, self).__init__("tallow", [])

    def __call__(self, val: gdb.Value) -> Optional[object]:
        try:
            code: int = val.type.strip_typedefs().code
            if code == gdb.TYPE_CODE_PTR:
                return lookup_pointer(val)
            if code == gdb.TYPE_CODE_STRUCT:
                return lookup_struct(val)
        except (gdb.error, gdb.MemoryError, RuntimeError):
            return None
        return None


def register(objfile: Optional[gdb.Objfile]) -> None:
    """Register the printers for `objfile` (or globally for None)."""
    gdb.printing.register_pretty_printer(objfile, TallowPrinter(), replace=True)


register(gdb.current_objfile())
