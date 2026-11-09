#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# org-snippets.sh - compile every Tallow example in the docs so they
# cannot drift from the compiler. A block opened with
#   #+begin_src tallow :tangle check
# must type-check; `:tangle run` must also compile and run warning-free;
# `:tangle tallow` blocks use features beyond the stage-0 subset and are
# checked only by tallow (--render-sub); blocks without :tangle are
# illustrative and skipped.
#
# Usage: bash tests/support/org-snippets.sh COMPILER [--render-sub]
# Example: bash tests/support/org-snippets.sh build/release/tallow0

set -euo pipefail

snippets () {
	if [[ $# -lt 1 ]]
	then
		echo 'snippets requires a compiler path'
		echo 'org-snippets.sh <compiler> [--render-sub]'
		exit 1
	fi

	local compiler="${1}"
	local -a mode_args=(--check)
	local full=0
	if [[ "${2:-}" == "--render-sub" ]]
	then
		mode_args=(check)
		full=1
	fi
	local root
	root="$(CDPATH='' cd -- "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
	local work
	work="$(mktemp -d "${root}/build/snippets.XXXXXX")"
	local count=0
	local status=0
	local doc

	shopt -s globstar nullglob
	for doc in "${root}"/docs/**/*.org
	do
		local n=0
		local mode=""
		local in_block=0
		local file=""
		local line
		local stem
		stem="$(basename "${doc}" .org)"
		local src_doc="${doc}"
		while IFS= read -r line
		do
			if [[ ${in_block} -eq 0 && "${line}" =~ ^[[:space:]]*\#\+begin_src\ tallow.*:tangle\ (check|run|tallow)([[:space:]]|$) ]]
			then
				mode="${BASH_REMATCH[1]}"
				n=$((n + 1))
				file="${work}/${stem}-${n}.tlw"
				: > "${file}"
				in_block=1
				continue
			fi
			if [[ ${in_block} -eq 1 && "${line}" =~ ^[[:space:]]*\#\+end_src ]]
			then
				in_block=0
				[[ "${mode}" == "tallow" && ${full} -eq 0 ]] && continue
				count=$((count + 1))
				if ! "${compiler}" "${mode_args[@]}" --std "${root}/std" "${file}" > "${work}/log" 2>&1
				then
					echo "org-snippets: ${stem}.org example ${n} (${mode}) does not check:" >&2
					cat "${work}/log" >&2
					status=1
				fi
				continue
			fi
			[[ ${in_block} -eq 1 ]] && printf '%s\n' "${line}" >> "${file}"
		done < "${src_doc}"
	done
	rm -rf "${work}"
	if [[ ${status} -eq 0 ]]
	then
		echo "  TEST    ${count} documentation examples check with $(basename "${compiler}")"
	fi
	return "${status}"
}

snippets "$@"
