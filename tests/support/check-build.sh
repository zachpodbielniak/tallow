#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# check-build.sh - properties of the build itself:
#   1. a generated header that is missing is made again (tlwlib.h,
#      tlwsuet.h come from the same render as their .c: grouped targets,
#      so `make -j` never compiles a test against a header that is not
#      there);
#   2. the build tree is usable through pkg-config without installing:
#      with PKG_CONFIG_PATH=OUTDIR, the NAME-uninstalled.pc files give a
#      tiny C host the tree's headers and libraries (libtallow-rt, and
#      libtallow-suet when it is built), and the host runs.
#
# Usage: bash tests/support/check-build.sh OUTDIR DEBUG SANITIZE HAVE_FFI [SANITIZE_FLAGS]
# Example: bash tests/support/check-build.sh build/release 0 0 1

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
		echo "check-build: a missing ${header} (in ${outdir}) is not made again:"
		echo "${plan}"
		return 1
	fi
	return 0
}

# uninstalled_host OUTDIR PACKAGE SANITIZE_FLAGS SOURCE WANT: SOURCE,
# compiled and linked with `pkg-config --cflags --libs PACKAGE` against
# the build tree, exits with WANT
uninstalled_host () {
	if [[ $# -ne 5 ]]
	then
		echo 'uninstalled_host() requires 5 positional arguments'
		echo 'uninstalled_host <outdir> <package> <sanitize-flags> <source> <want>'
		exit 1
	fi

	local outdir="${1}"
	local package="${2}"
	local san="${3}"
	local source="${4}"
	local want="${5}"
	local work
	local flags
	local rc=0
	local -a san_flags=()

	work="$(mktemp -d "${outdir}/check-build.XXXXXX")"
	if [[ -n "${san}" ]]
	then
		read -r -a san_flags <<< "${san}"
	fi
	printf '%s\n' "${source}" > "${work}/host.c"
	if ! flags="$(PKG_CONFIG_PATH="${outdir}" pkg-config --cflags --libs "${package}")"
	then
		echo "check-build: pkg-config finds no ${package} in ${outdir}"
		rm -rf "${work}"
		return 1
	fi
	if [[ "${flags}" != *"-I$(pwd)/src/"* || "${flags}" != *"-L$(pwd)/${outdir}"* ]]
	then
		echo "check-build: ${package} in ${outdir} does not point at the tree: ${flags}"
		rm -rf "${work}"
		return 1
	fi
	# shellcheck disable=SC2086 # pkg-config output is a list of words
	if ! gcc -std=gnu89 -Wall -Wextra -Werror "${san_flags[@]}" -o "${work}/host" "${work}/host.c" ${flags}
	then
		echo "check-build: a host does not build against ${package} from ${outdir}"
		rm -rf "${work}"
		return 1
	fi
	ASAN_OPTIONS=detect_leaks=0 "${work}/host" || rc=$?
	rm -rf "${work}"
	if [[ "${rc}" -ne "${want}" ]]
	then
		echo "check-build: the ${package} host exited ${rc}, not ${want}"
		return 1
	fi
	return 0
}

check_build () {
	if [[ $# -lt 4 ]]
	then
		echo 'check_build() requires at least 4 positional arguments'
		echo 'check-build.sh <outdir> <debug> <sanitize> <have-ffi> [sanitize-flags]'
		exit 1
	fi

	local outdir="${1}"
	local debug="${2}"
	local sanitize="${3}"
	local have_ffi="${4}"
	local san="${5:-}"
	local failed=0
	local rt_host
	local suet_host

	header_remade "${outdir}" "${debug}" "${sanitize}" "${outdir}/libtallow/tlwlib.h" || failed=1
	header_remade "${outdir}" "${debug}" "${sanitize}" "${outdir}/libtallow-suet/tlwsuet.h" || failed=1

	rt_host='#include <tallow-rt.h>
int
main(void){
	return tlw_str_starts_with("tallow", "tal") ? 7 : 1;
}'
	uninstalled_host "${outdir}" tallow-rt-1.0 "${san}" "${rt_host}" 7 || failed=1
	if [[ "${have_ffi}" == "1" ]]
	then
		suet_host='#include <tallow-suet.h>
int
main(void){
	TallowSuet *s;
	GError *error = NULL;
	gint status = -1;

	s = tallow_suet_new();
	if (!tallow_suet_run_source(s, "t.tlw", "fn main() -> int {\n\treturn 7;\n}\n", NULL, &status, &error))
		return 100;
	g_object_unref(s);
	return status;
}'
		uninstalled_host "${outdir}" tallow-suet-1.0 "${san}" "${suet_host}" 7 || failed=1
	fi
	if [[ "${failed}" -ne 0 ]]
	then
		exit 1
	fi
	echo "  check-build: generated headers are made with their C; hosts build against the tree with pkg-config"
}

check_build "$@"
