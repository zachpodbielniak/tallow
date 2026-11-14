#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# verify-self.sh - `tallow verify` over the contracts of tallow's own
# sources that fall inside its fragment (integers and booleans; functions
# outside it are reported skipped and stay checked at run time and
# fuzzed). Needs z3 or cvc5. Each report lands in OUT/NAME.log.
#
# Usage: bash tests/support/verify-self.sh TALLOW OUT
# Example: make verify-self
#          bash tests/support/verify-self.sh build/release/tallow build/release/verify-self

set -euo pipefail

# a file, then extra `tallow verify` options
roots () {
	cat <<'EOF'
std/tallow/math.tlw
src/compiler/tallowc/util.tlw
src/compiler/tallowc/pos.tlw
src/compiler/suet/bc.tlw
std/tallow/fuzz.tlw --no-overflow
EOF
}

verify_self () {
	if [[ $# -ne 2 ]]
	then
		echo 'verify_self() requires 2 positional arguments'
		echo 'verify-self.sh <tallow> <out-dir>'
		exit 1
	fi

	local tallow="${1}"
	local out="${2}"
	if ! command -v z3 > /dev/null && ! command -v cvc5 > /dev/null && [[ -z "${TALLOW_SMT:-}" ]]
	then
		echo "verify-self.sh: no SMT solver (Fedora package: z3 or cvc5)" >&2
		exit 1
	fi
	mkdir -p "${out}"

	local file
	local -a opts
	local log
	local failed=0
	while read -r file rest
	do
		# shellcheck disable=SC2206 # the options are words
		opts=(${rest})
		log="${out}/$(echo "${file%.tlw}" | tr '/' '_').log"
		if "${tallow}" verify -I src/compiler --std std "${opts[@]}" "${file}" > "${log}" 2>&1
		then
			echo "  VERIFY  ${file} ${rest}: $(tail -n 1 "${log}")"
		else
			echo "  VERIFY  ${file} ${rest}: FAILED"
			grep -v '^  proved' "${log}"
			failed=1
		fi
	done < <(roots)
	return "${failed}"
}

verify_self "$@"
