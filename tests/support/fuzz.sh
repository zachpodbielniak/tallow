#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# fuzz.sh - long opt-in fuzzing of tallow0 with AFL++ (`make fuzz`).
# Seeds are the corpus sources; findings land in build/fuzz/out.
#
# Usage: bash tests/support/fuzz.sh PATH/TO/tallow0 [seconds]
# Example: make fuzz            # one hour
#          bash tests/support/fuzz.sh build/release/tallow0 600

set -euo pipefail

run_fuzz () {
	if [[ $# -lt 1 ]]
	then
		echo 'run_fuzz requires the tallow0 path'
		echo 'fuzz.sh <tallow0> [seconds]'
		exit 1
	fi

	local tallow0="${1}"
	local seconds="${2:-3600}"
	local root
	root="$(CDPATH='' cd -- "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"

	if ! command -v afl-fuzz > /dev/null
	then
		echo "fuzz.sh: afl-fuzz not found (Fedora package: american-fuzzy-lop)" >&2
		exit 1
	fi

	local work="${root}/build/fuzz"
	mkdir -p "${work}/in" "${work}/out"
	cp "${root}"/tests/corpus/*/*.tlw "${work}/in/"
	AFL_SKIP_CPUFREQ=1 timeout "${seconds}" afl-fuzz -i "${work}/in" -o "${work}/out" -- \
		"${tallow0}" --std "${root}/std" --check @@ || true
	echo "fuzz.sh: crashes (if any) are in ${work}/out/default/crashes"
}

run_fuzz "$@"
