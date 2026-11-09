#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# check-lowering.sh - docs/reference/lowering.org is the contract: every
# row's last column names the corpus case that pins it (NAME means
# tests/corpus/lowering/NAME.tlw, DIR/NAME means tests/corpus/DIR/NAME.tlw),
# every named case must exist, and every lowering case must be named.
#
# Usage: bash tests/support/check-lowering.sh
# Example: make tests

set -euo pipefail

root="$(CDPATH='' cd -- "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
doc="${root}/docs/reference/lowering.org"

check_lowering () {
	local status=0
	local -A named=()
	local line
	local golden

	while IFS= read -r line
	do
		[[ "${line}" =~ ^\|.*\|[[:space:]]*([A-Za-z0-9_/]+)[[:space:]]*\|[[:space:]]*$ ]] || continue
		golden="${BASH_REMATCH[1]}"
		[[ "${golden}" == "Golden" ]] && continue
		named["${golden}"]=1
		local path
		if [[ "${golden}" == */* ]]
		then
			path="${root}/tests/corpus/${golden}.tlw"
		else
			path="${root}/tests/corpus/lowering/${golden}.tlw"
		fi
		if [[ ! -f "${path}" ]]
		then
			echo "check-lowering: lowering.org names '${golden}' but ${path#"${root}"/} does not exist" >&2
			status=1
		fi
	done < "${doc}"

	local f
	for f in "${root}"/tests/corpus/lowering/*.tlw
	do
		local name
		name="$(basename "${f}" .tlw)"
		if [[ -z "${named[${name}]:-}" ]]
		then
			echo "check-lowering: tests/corpus/lowering/${name}.tlw is not named by any row of lowering.org" >&2
			status=1
		fi
	done
	if [[ ${status} -eq 0 ]]
	then
		echo "  TEST    lowering table rows match ${#named[@]} corpus cases"
	fi
	return "${status}"
}

check_lowering "$@"
