#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# fuzz-self.sh - `tallow fuzz` over tallow's own contracts (`make
# fuzz-self`): the contracted modules of src/compiler/ and std/ and the
# property files under tests/fuzz/, each a root of its own, with a fixed
# seed. A root's report lands in OUT/NAME.log; a failing root prints its
# shrunk counterexample and the command that reproduces it, and the run
# fails. Roots run in parallel (JOBS at a time).
#
# Usage: bash tests/support/fuzz-self.sh TALLOW OUT [SEED] [RUNS] [JOBS]
# Example: make fuzz-self
#          make fuzz-self FUZZ_SELF_RUNS=5000 FUZZ_SELF_SEED=random
#          bash tests/support/fuzz-self.sh build/release/tallow build/release/fuzz-self 42 1000 8

set -euo pipefail

# the roots: a file, then the `-f` functions to fuzz (none: every
# function with a contract). Functions left out need inputs the fuzzer
# cannot draw well (consistent line tables: pos.tlw's offset_at,
# u16_offset, col_of and pos_offset build since 0.35.2, units and all,
# but break line_end's requires on a random table; a Diag, a Buf), or
# allocate what a huge length asks for; the property files cover them.
# 0.35.2 added util.tlw (xdigit_value's `||` ranges are read as
# alternatives), tallow.list (generics, instantiated) and the rest of
# tallow.fuzz (gen_str's `max_len >= min_len` is a dependent bound).
roots () {
	cat <<'EOF'
src/compiler/tallowc/units.tlw
src/compiler/tallowc/util.tlw
src/compiler/tallowc/pos.tlw utf8_width u16_width line_starts u16_units
src/compiler/tallowc/yaml.tlw utf8_bytes
src/compiler/tallowc/manifest.tlw yq
src/compiler/tallowc/diag.tlw diag_codes codes_ascending
src/compiler/suet/bc.tlw op_arity op_name
src/compiler/suet/trace.tlw hex16
src/compiler/suet/rt.tlw parse_spec suet_trunc
std/tallow/math.tlw
std/tallow/fuzz.tlw
std/tallow/list.tlw
tests/fuzz/json_fuzz.tlw
tests/fuzz/pos_fuzz.tlw
tests/fuzz/manifest_fuzz.tlw
tests/fuzz/fuzzgen_fuzz.tlw
tests/fuzz/suet_fuzz.tlw
tests/fuzz/trace_fuzz.tlw
EOF
}

# fuzz one root: FILE [FN...]; the report in OUT/NAME.log, or the failure on stdout
fuzz_root () {
	if [[ $# -lt 1 ]]
	then
		echo 'fuzz_root() requires a file'
		echo 'fuzz_root <file> [function...]'
		exit 1
	fi

	local file="${1}"
	shift
	local name
	name="$(echo "${file%.tlw}" | tr '/' '_')"
	local log="${OUT}/${name}.log"
	local -a fns=()
	local f
	for f in "$@"
	do
		fns+=(-f "${f}")
	done
	if "${TALLOW}" fuzz --seed "${SEED}" --runs "${RUNS}" -I src/compiler --std std "${fns[@]}" "${file}" > "${log}.tmp" 2>&1
	then
		mv "${log}.tmp" "${log}"
		echo "  FUZZ    ${file}: $(tail -n 1 "${log}")"
	else
		echo "  FUZZ    ${file}: FAILED"
		cat "${log}.tmp"
		return 1
	fi
}

fuzz_self () {
	if [[ $# -lt 2 ]]
	then
		echo 'fuzz_self() requires 2 positional arguments'
		echo 'fuzz-self.sh <tallow> <out-dir> [seed] [runs] [jobs]'
		exit 1
	fi

	TALLOW="$(realpath "${1}")"
	OUT="${2}"
	SEED="${3:-20261114}"
	RUNS="${4:-200}"
	local jobs="${5:-4}"
	if [[ "${SEED}" == "random" ]]
	then
		SEED="${RANDOM}${RANDOM}"
	fi
	export TALLOW OUT SEED RUNS
	mkdir -p "${OUT}"
	echo "  FUZZ    seed ${SEED}, ${RUNS} runs per function"

	local -a pids=()
	local line
	local failed=0
	local pid
	while read -r line
	do
		# shellcheck disable=SC2086 # the line is the file and its functions
		fuzz_root ${line} &
		pids+=($!)
		if [[ ${#pids[@]} -ge ${jobs} ]]
		then
			wait "${pids[0]}" || failed=1
			pids=("${pids[@]:1}")
		fi
	done < <(roots)
	for pid in "${pids[@]}"
	do
		wait "${pid}" || failed=1
	done
	if [[ ${failed} -ne 0 ]]
	then
		echo "fuzz-self: a root failed (seed ${SEED}); its reproduce: line repeats it" >&2
		exit 1
	fi
}

fuzz_self "$@"
