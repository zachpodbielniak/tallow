#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# check-diagnostics.sh - every diagnostic code the compilers define is
# documented in docs/reference/diagnostics.org, and every documented code
# exists. Also checks that each code tallow0 can emit has an errors/ case
# or a unit test mentioning it.
#
# Usage: bash tests/support/check-diagnostics.sh
# Example: make tests  (runs this after the GTest binaries)

set -euo pipefail

root="$(CDPATH='' cd -- "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
table="${root}/stage0/tlw0-common.c"
doc="${root}/docs/reference/diagnostics.org"

check_diagnostics () {
	if [[ ! -f "${doc}" ]]
	then
		echo "check-diagnostics: missing ${doc}" >&2
		exit 1
	fi

	local code_list
	local doc_list
	code_list="$(grep -oE '\{ "E[0-9]{4}"' "${table}" | grep -oE 'E[0-9]{4}' | sort -u)"
	doc_list="$(grep -oE '^\*\* E[0-9]{4}' "${doc}" | grep -oE 'E[0-9]{4}' | sort -u)"

	local missing_doc
	local missing_code
	missing_doc="$(comm -23 <(printf '%s\n' "${code_list}") <(printf '%s\n' "${doc_list}"))"
	missing_code="$(comm -13 <(printf '%s\n' "${code_list}") <(printf '%s\n' "${doc_list}"))"

	local status=0
	if [[ -n "${missing_doc}" ]]
	then
		echo "check-diagnostics: codes without a docs/reference/diagnostics.org entry:" >&2
		printf '  %s\n' "${missing_doc}" >&2
		status=1
	fi
	if [[ -n "${missing_code}" ]]
	then
		echo "check-diagnostics: documented codes the compiler does not define:" >&2
		printf '  %s\n' "${missing_code}" >&2
		status=1
	fi

	# every code used in tallow0's sources is tested somewhere
	local used
	used="$(grep -ohE '"E[0-9]{4}"' "${root}"/stage0/tlw0-{lexer,parser,check,emit}.c | tr -d '"' | sort -u)"
	local code
	for code in ${used}
	do
		if ! grep -rqs "${code}" "${root}/tests/corpus/errors" "${root}/tests/stage0"
		then
			echo "check-diagnostics: ${code} is emitted by tallow0 but no test exercises it" >&2
			status=1
		fi
	done

	if [[ ${status} -eq 0 ]]
	then
		echo "  TEST    diagnostics table matches docs ($(wc -w <<< "${code_list}") codes)"
	fi
	return "${status}"
}

check_diagnostics "$@"
