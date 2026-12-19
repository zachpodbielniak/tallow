#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# check-diagnostics.sh - every diagnostic code the compilers define is
# documented in docs/reference/diagnostics.org, and every documented code
# exists. Also checks that each code the compiler emits has an errors/ case
# or a tests/corpus/manifest/ case or a test mentioning it. The kinds
# `tallow check --unsafe-report` counts (risk_kinds) are held to the table in
# docs/reference/manifest.org the same way.
#
# Usage: bash tests/support/check-diagnostics.sh
# Example: make tests  (runs this after the GTest binaries)

set -euo pipefail

root="$(CDPATH='' cd -- "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
table="${root}/src/compiler/tallowc/diag.tlw"
doc="${root}/docs/reference/diagnostics.org"

check_diagnostics () {
	if [[ ! -f "${doc}" ]]
	then
		echo "check-diagnostics: missing ${doc}" >&2
		exit 1
	fi

	local code_list
	local doc_list
	code_list="$(grep -oE '^	"[EW][0-9]{4} ' "${table}" | grep -oE '[EW][0-9]{4}' | sort -u)"
	doc_list="$(grep -oE '^\*\* [EW][0-9]{4}' "${doc}" | grep -oE '[EW][0-9]{4}' | sort -u)"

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

	# every code the compiler emits is tested somewhere, except the few that
	# depend on the machine (a missing Lua) or cannot be provoked from a file
	local used
	used="$(grep -ohE '"[EW][0-9]{4}"' "${root}"/src/compiler/tallowc/*.tlw | tr -d '"' | sort -u)"
	local exempt=" E0807 E0802 "
	local code
	for code in ${used}
	do
		[[ "${exempt}" == *" ${code} "* ]] && continue
		if ! grep -rqs "${code}" "${root}/tests/corpus/errors" "${root}/tests/corpus/manifest" "${root}/tests"/*.c
		then
			echo "check-diagnostics: ${code} is emitted by tallow but no test exercises it" >&2
			status=1
		fi
	done

	# the named risks: safe by default, risk by name (docs/language/safety.org)
	local kinds
	local kind
	kinds="$(sed -n '/^pure fn risk_kinds/,/;$/p' "${root}/src/compiler/tallowc/types.tlw" | grep -oE '"[a-z ]+"' | tr -d '"')"
	if [[ -z "${kinds}" ]]
	then
		echo "check-diagnostics: cannot read risk_kinds() in types.tlw" >&2
		status=1
	fi
	while IFS= read -r kind
	do
		if ! grep -qE "^\\|.*=${kind}=.*\\|" "${root}/docs/reference/manifest.org"
		then
			echo "check-diagnostics: the risk kind \`${kind}\` is not in the table of docs/reference/manifest.org" >&2
			status=1
		fi
	done <<< "${kinds}"

	if [[ ${status} -eq 0 ]]
	then
		echo "  TEST    diagnostics table matches docs ($(wc -w <<< "${code_list}") codes)"
	fi
	return "${status}"
}

check_diagnostics "$@"
