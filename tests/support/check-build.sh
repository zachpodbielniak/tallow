#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# check-build.sh - properties of the build itself:
#   1. a generated header that is missing is made again (tallow-api.h,
#      tallow-suet-api.h, tlwsuet.h come from the same render as their .c: grouped targets,
#      so `make -j` never compiles a test against a header that is not
#      there);
#   2. the build tree is usable through pkg-config without installing:
#      with PKG_CONFIG_PATH=OUTDIR, the NAME-uninstalled.pc files give a
#      tiny C host the tree's headers and libraries (libtallow-rt, and
#      libtallow-suet when it is built), and the host runs;
#   3. one runtime per process: those hosts hold one libtallow-rt, a host
#      that links the static one as well is warned, and a Tallow program
#      importing TallowSuet-1.0 (`tallow build`) links the shared one;
#   4. `tallow --version` follows HEAD (0.32.3): a build at another commit
#      relinks tallow, and the tree's tallow names the commit it is at.
#
# Usage: bash tests/support/check-build.sh OUTDIR DEBUG SANITIZE HAVE_FFI [SANITIZE_FLAGS [TALLOW]]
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
	if [[ "${status}" -ne 0 || "${plan}" != *" render "*" ${header}"* ]]
	then
		echo "check-build: a missing ${header} (in ${outdir}) is not made again:"
		echo "${plan}"
		return 1
	fi
	return 0
}

# version_follows_head OUTDIR DEBUG SANITIZE [TALLOW]: a build at another
# commit relinks tallow (a dry run of make with another GIT_SHA plans the
# stage 2 link), and, in a git work tree, TALLOW --version names HEAD
version_follows_head () {
	if [[ $# -lt 3 ]]
	then
		echo 'version_follows_head() requires at least 3 positional arguments'
		echo 'version_follows_head <outdir> <debug> <sanitize> [tallow]'
		exit 1
	fi

	local outdir="${1}"
	local debug="${2}"
	local sanitize="${3}"
	local tallow="${4:-}"
	local plan
	local head
	local version
	local status=0

	plan="$(make --no-print-directory -n DEBUG="${debug}" SANITIZE="${sanitize}" GIT_SHA=0000000 "${outdir}/tallow" 2>&1)" || status=$?
	if [[ "${status}" -ne 0 || "${plan}" != *"-o ${outdir}/stage2/tallow "* ]]
	then
		echo "check-build: a build at another commit does not relink ${outdir}/tallow, so --version would name a stale commit:"
		echo "${plan}"
		return 1
	fi
	if [[ -n "${tallow}" ]] && head="$(git rev-parse --short HEAD 2>/dev/null)"
	then
		version="$("${tallow}" --version)"
		if [[ "${version}" != *"(${head})"* ]]
		then
			echo "check-build: ${tallow} --version says '${version}', but HEAD is ${head}"
			return 1
		fi
	fi
	return 0
}

# uninstalled_host OUTDIR PACKAGE SANITIZE_FLAGS SOURCE WANT [MODE]:
# SOURCE, compiled and linked with `pkg-config --cflags --libs PACKAGE`
# against the build tree, exits with WANT and holds one runtime; with
# MODE "static-rt" the static runtime is linked as well, and the second
# copy must warn
uninstalled_host () {
	if [[ $# -lt 5 ]]
	then
		echo 'uninstalled_host() requires 5 or 6 positional arguments'
		echo 'uninstalled_host <outdir> <package> <sanitize-flags> <source> <want> [mode]'
		exit 1
	fi

	local outdir="${1}"
	local package="${2}"
	local san="${3}"
	local source="${4}"
	local want="${5}"
	local mode="${6:-single}"
	local work
	local flags
	local err
	local asan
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
	if [[ "${flags}" != *"-I$(pwd -P)/src/"* || "${flags}" != *"-L$(pwd -P)/${outdir}"* ]]
	then
		echo "check-build: ${package} in ${outdir} does not point at the tree: ${flags}"
		rm -rf "${work}"
		return 1
	fi
	if [[ "${mode}" == "static-rt" ]]
	then
		# the mistake: the static runtime as well as the shared one
		flags="${outdir}/libtallow-rt-1.0.a ${flags}"
	fi
	# shellcheck disable=SC2086 # pkg-config output is a list of words
	if ! gcc -std=gnu89 -Wall -Wextra -Werror "${san_flags[@]}" -o "${work}/host" "${work}/host.c" ${flags}
	then
		echo "check-build: a host does not build against ${package} from ${outdir}"
		rm -rf "${work}"
		return 1
	fi
	# two runtimes are an ODR violation ASan reports by itself; here it is
	# the case under test, so let the runtime's own warning say it
	asan="detect_leaks=0"
	if [[ "${mode}" == "static-rt" ]]
	then
		asan="${asan}:detect_odr_violation=0"
	fi
	ASAN_OPTIONS="${asan}" "${work}/host" 2> "${work}/err" || rc=$?
	err="$(cat "${work}/err")"
	rm -rf "${work}"
	if [[ "${rc}" -ne "${want}" ]]
	then
		echo "check-build: the ${package} host (${mode}) exited ${rc}, not ${want}: ${err}"
		return 1
	fi
	# one runtime per process: a second copy says so, one copy is quiet
	if [[ "${mode}" == "static-rt" && "${err}" != *"libtallow-rt is loaded twice"* ]]
	then
		echo "check-build: a host with two runtimes did not warn: ${err}"
		return 1
	fi
	if [[ "${mode}" != "static-rt" && "${err}" == *"loaded twice"* ]]
	then
		echo "check-build: a ${package} host built with pkg-config has two runtimes: ${err}"
		return 1
	fi
	return 0
}

# tallow_program_host OUTDIR TALLOW: a Tallow program that imports
# TallowSuet-1.0's GIR, built by `tallow build`, links the tree's shared
# runtime (the one libtallow-suet uses), finds libtallow-suet through the
# -uninstalled.pc and runs with one runtime; skipped without the GIR
tallow_program_host () {
	if [[ $# -ne 2 ]]
	then
		echo 'tallow_program_host() requires 2 positional arguments'
		echo 'tallow_program_host <outdir> <tallow>'
		exit 1
	fi

	local outdir="${1}"
	local tallow="${2}"
	local work
	local out
	local rc=0

	if [[ ! -f "${outdir}/TallowSuet-1.0.gir" || ! -x "${tallow}" ]]
	then
		return 0
	fi
	work="$(mktemp -d "${outdir}/check-build.XXXXXX")"
	cat > "${work}/vmhost.tlw" <<'TLW'
import TallowSuet from gir "TallowSuet-1.0";

fn main() -> int ! GError {
	let vm = TallowSuet.Suet.new();
	vm.load_source("p.tlw", "fn twice(n: i64) -> i64 {\n\treturn n * 2;\n}\n")?;
	print("loaded ${vm.has_function("twice")}");
	return 0;
}
TLW
	out="$(TALLOW_GIR_PATH="$(pwd -P)/${outdir}" ASAN_OPTIONS=detect_leaks=0 "${tallow}" run "${work}/vmhost.tlw" 2>&1)" || rc=$?
	rm -rf "${work}"
	if [[ "${rc}" -ne 0 || "${out}" != "loaded true" ]]
	then
		echo "check-build: a Tallow program importing TallowSuet-1.0 (exit ${rc}) printed: ${out}"
		return 1
	fi
	return 0
}

check_build () {
	if [[ $# -lt 4 ]]
	then
		echo 'check_build() requires at least 4 positional arguments'
		echo 'check-build.sh <outdir> <debug> <sanitize> <have-ffi> [sanitize-flags [tallow]]'
		exit 1
	fi

	local outdir="${1}"
	local debug="${2}"
	local sanitize="${3}"
	local have_ffi="${4}"
	local san="${5:-}"
	local tallow="${6:-}"
	local failed=0
	local rt_host
	local suet_host
	local dup_host

	header_remade "${outdir}" "${debug}" "${sanitize}" "${outdir}/libtallow/tallow-api.h" || failed=1
	header_remade "${outdir}" "${debug}" "${sanitize}" "${outdir}/libtallow-suet/tlwsuet.h" || failed=1
	header_remade "${outdir}" "${debug}" "${sanitize}" "${outdir}/libtallow-suet/tallow-suet-api.h" || failed=1
	version_follows_head "${outdir}" "${debug}" "${sanitize}" "${tallow}" || failed=1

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
		# the same host using the runtime itself, with libtallow-rt-1.0.a linked too
		dup_host="#include <tallow-rt.h>"$'\n'"${suet_host/return status;/return tlw_str_starts_with(\"ab\", \"a\") ? status : 1;}"
		uninstalled_host "${outdir}" tallow-suet-1.0 "${san}" "${dup_host}" 7 static-rt || failed=1
		if [[ -n "${tallow}" ]]
		then
			tallow_program_host "${outdir}" "${tallow}" || failed=1
		fi
	fi
	if [[ "${failed}" -ne 0 ]]
	then
		exit 1
	fi
	echo "  check-build: generated headers are made with their C; tallow --version follows HEAD; hosts build against the tree with pkg-config, with one runtime"
}

check_build "$@"
