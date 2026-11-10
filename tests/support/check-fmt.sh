#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# check-fmt.sh - `tallow fmt` properties over every Tallow source we have:
#   1. idempotent: fmt(fmt(x)) == fmt(x);
#   2. layout only: a formatted program renders to the same C (checked for
#      corpus programs that render, without #line directives);
#   3. src/compiler/, std/ and examples/ are formatted (`tallow fmt --check`).
#
# Usage: bash tests/support/check-fmt.sh build/release/tallow
# Example: make tests

set -euo pipefail

check_fmt () {
	if [[ $# -ne 1 ]]
	then
		echo 'check_fmt requires 1 positional argument'
		echo 'check-fmt.sh <tallow>'
		exit 1
	fi

	local tallow="${1}"
	local root
	root="$(CDPATH='' cd -- "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
	local work
	work="$(mktemp -d "${root}/build/fmt.XXXXXX")"
	local status=0
	local count=0
	local rendered=0
	local f

	shopt -s globstar nullglob
	for f in "${root}"/tests/corpus/**/*.tlw "${root}"/src/compiler/**/*.tlw "${root}"/std/**/*.tlw "${root}"/examples/**/*.tlw
	do
		count=$((count + 1))
		"${tallow}" fmt "${f}" > "${work}/once.tlw"
		"${tallow}" fmt "${work}/once.tlw" > "${work}/twice.tlw"
		if ! cmp -s "${work}/once.tlw" "${work}/twice.tlw"
		then
			echo "check-fmt: formatting ${f#"${root}"/} is not idempotent" >&2
			diff "${work}/once.tlw" "${work}/twice.tlw" >&2 || true
			status=1
		fi
		# same C: render the original and a formatted copy beside it
		case "${f}" in
			*/corpus/run/*|*/corpus/lowering/*|*/corpus/leaks/*)
				grep -q '^module ' "${f}" && continue
				local copy
				copy="$(dirname "${f}")/.fmt-check-$$.tlw"
				cp "${work}/once.tlw" "${copy}"
				if "${tallow}" render --no-line "${f}" > "${work}/a.c" 2>/dev/null
				then
					rendered=$((rendered + 1))
					# the C names its source file: the copy's name stands in for it
					if ! "${tallow}" render --no-line "${copy}" 2>/dev/null |
					     sed "s|$(basename "${copy}")|$(basename "${f}")|g" > "${work}/b.c" ||
					   ! cmp -s <(tail -n +2 "${work}/a.c") <(tail -n +2 "${work}/b.c")
					then
						echo "check-fmt: formatting changed the program ${f#"${root}"/}" >&2
						status=1
					fi
				fi
				rm -f "${copy}"
				;;
		esac
	done
	for f in "${root}"/src/compiler/**/*.tlw "${root}"/std/**/*.tlw "${root}"/examples/**/*.tlw
	do
		if ! "${tallow}" fmt --check "${f}" > /dev/null
		then
			echo "check-fmt: ${f#"${root}"/} is not formatted (tallow fmt -w)" >&2
			status=1
		fi
	done
	rm -rf "${work}"
	if [[ ${status} -eq 0 ]]
	then
		echo "  TEST    tallow fmt: ${count} sources idempotent, ${rendered} programs render the same"
	fi
	return "${status}"
}

check_fmt "$@"
