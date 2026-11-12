#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# check-build.sh - properties of the build itself:
#   1. a generated header that is missing is made again (tlwlib.h,
#      tlwsuet.h come from the same render as their .c: grouped targets,
#      so `make -j` never compiles a test against a header that is not
#      there).
#
# Usage: bash tests/support/check-build.sh OUTDIR DEBUG SANITIZE
# Example: bash tests/support/check-build.sh build/release 0 0

set -euo pipefail

# header_remade OUTDIR DEBUG SANITIZE HEADER: with HEADER moved aside, a
# dry run of make plans the render that writes it
header_remade () {
	if [[ $# -ne 4 ]]
	then
		echo 'header_remade() requires 4 positional arguments'
		echo 'header_remade <outdir> <debug> <sanitize> <header>'
		exit 1
	fi

	local outdir="${1}"
	local debug="${2}"
	local sanitize="${3}"
	local header="${4}"
	local plan
	local status=0

	if [[ ! -f "${header}" ]]
	then
		return 0
	fi
	mv "${header}" "${header}.check-build"
	plan="$(make --no-print-directory -n DEBUG="${debug}" SANITIZE="${sanitize}" "${header}" 2>&1)" || status=$?
	mv "${header}.check-build" "${header}"
	if [[ "${status}" -ne 0 || "${plan}" != *" render "*"-H ${header}"* ]]
	then
		echo "check-build: a missing ${header} is not made again:"
		echo "${plan}"
		return 1
	fi
	return 0
}

check_build () {
	if [[ $# -ne 3 ]]
	then
		echo 'check_build() requires 3 positional arguments'
		echo 'check-build.sh <outdir> <debug> <sanitize>'
		exit 1
	fi

	local outdir="${1}"
	local debug="${2}"
	local sanitize="${3}"
	local failed=0

	header_remade "${outdir}" "${debug}" "${sanitize}" "${outdir}/libtallow/tlwlib.h" || failed=1
	header_remade "${outdir}" "${debug}" "${sanitize}" "${outdir}/libtallow-suet/tlwsuet.h" || failed=1
	if [[ "${failed}" -ne 0 ]]
	then
		exit 1
	fi
	echo "  check-build: generated headers are made with their C"
}

check_build "$@"
