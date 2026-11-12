#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# check-examples.sh - build every program under examples/ and run the ones
# that can run headless, comparing their output with expected.out.
#
# Each examples/NAME/ directory holds one program (NAME.tlw) and optionally:
#   expected.out   run the program and compare its stdout
#   test.display   the program needs a display: build it, do not run it
#   test.args      the program's arguments, one per line
#   test.stdin     the program's stdin
#   test.needs     pkg-config modules it needs (@lua = the configured Lua);
#                  a missing module skips the example instead of failing
#   tallow.yaml    a project (0.20): `tallow build` and `tallow test` with no
#                  file, then build/NAME runs against expected.out
#   consumer.c     a library example: render NAME.tlw with -H and --gir,
#                  check the GIR with g-ir-compiler, build the C consumer
#                  against it and run that instead
# Every example runs in a scratch copy of its directory, so it may write
# files. Output is compared under LC_ALL=C; TLW_UPDATE_GOLDEN=1 writes
# expected.out from the actual output instead of comparing.
#
# Usage: bash tests/support/check-examples.sh TALLOW OUTDIR [LUA_PKG] [SAN_FLAGS]
# SAN_FLAGS are the build's -fsanitize flags (SANITIZE=1), which the C
# consumer of a library example needs to link the sanitized runtime.
# Example: bash tests/support/check-examples.sh build/release/tallow build/release lua

set -euo pipefail

# the source directory of the example being checked (for TLW_UPDATE_GOLDEN)
EXAMPLE_SRC=""

# needs_met NEEDS_FILE LUA_PKG: every module listed exists
needs_met () {
	if [[ $# -ne 2 ]]
	then
		echo 'needs_met() requires 2 positional arguments'
		echo 'needs_met <needs-file> <lua-pkg>'
		exit 1
	fi

	local file="${1}"
	local lua_pkg="${2}"
	local mod
	local -a mods=()

	[[ -f "${file}" ]] || return 0
	read -r -a mods < "${file}"
	for mod in "${mods[@]}"
	do
		if [[ "${mod}" == "@lua" ]]
		then
			[[ -n "${lua_pkg}" ]] || return 1
			mod="${lua_pkg}"
		fi
		pkg-config --exists "${mod}" || return 1
	done
	return 0
}

# run_and_compare DIR EXE: run EXE in DIR with test.args / test.stdin
run_and_compare () {
	if [[ $# -ne 2 ]]
	then
		echo 'run_and_compare() requires 2 positional arguments'
		echo 'run_and_compare <dir> <exe>'
		exit 1
	fi

	local dir="${1}"
	local exe="${2}"
	local -a args=()
	local stdin_file="/dev/null"

	if [[ -f "${dir}/test.args" ]]
	then
		mapfile -t args < "${dir}/test.args"
	fi
	[[ -f "${dir}/test.stdin" ]] && stdin_file="${dir}/test.stdin"
	local rc=0
	# leaks inside the libraries examples use are not ours to find here (the
	# corpus is the leak test), so LeakSanitizer is off for examples
	(cd "${dir}" && LC_ALL=C ASAN_OPTIONS=detect_leaks=0 timeout 120 "${exe}" "${args[@]}" \
		< "${stdin_file}" > "${dir}/actual.out" 2> "${dir}/actual.err") || rc=$?
	if [[ ${rc} -ne 0 ]]
	then
		echo "exit status ${rc}; stderr:" >&2
		cat "${dir}/actual.err" >&2
		return 1
	fi
	if [[ "${TLW_UPDATE_GOLDEN:-0}" == "1" ]]
	then
		cp "${dir}/actual.out" "${EXAMPLE_SRC}/expected.out"
		return 0
	fi
	if ! diff -u "${dir}/expected.out" "${dir}/actual.out" > "${dir}/diff.txt"
	then
		cat "${dir}/diff.txt" >&2
		return 1
	fi
	return 0
}

check_examples () {
	if [[ $# -lt 2 ]]
	then
		echo 'check_examples() requires at least 2 positional arguments'
		echo 'check_examples <tallow> <outdir> [lua-pkg] [san-flags]'
		exit 1
	fi

	local tallow
	local outdir
	tallow="$(realpath "${1}")"
	outdir="$(realpath "${2}")"
	local lua_pkg="${3:-}"
	local san_flags="${4:-}"
	local root
	root="$(CDPATH='' cd -- "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
	local work="${outdir}/examples"
	local std="${root}/std"
	local -a cflags=()
	local -a libs=()
	read -r -a cflags <<< "-std=gnu89 -Wall -Wextra -Werror ${san_flags} -I${root}/src/runtime $(pkg-config --cflags gio-2.0)"
	read -r -a libs <<< "${outdir}/libtallow-rt-1.0.a $(pkg-config --libs gio-2.0) -lm ${san_flags}"
	local status=0
	local built=0
	local ran=0
	local skipped=0
	local src
	local name
	local dir

	rm -rf "${work}"
	mkdir -p "${work}"
	for src in "${root}"/examples/*/
	do
		name="$(basename "${src}")"
		if ! needs_met "${src}/test.needs" "${lua_pkg}"
		then
			echo "  SKIP    examples/${name} (needs $(tr '\n' ' ' < "${src}/test.needs"))"
			skipped=$((skipped + 1))
			continue
		fi
		dir="${work}/${name}"
		cp -r "${src}" "${dir}"
		EXAMPLE_SRC="${src%/}"

		if [[ -f "${dir}/consumer.c" ]]
		then
			# a library: header + GIR, the GIR compiles, a C program uses it
			if ! (cd "${dir}" \
				&& "${tallow}" render --std "${std}" --no-line "${name%-lib}.tlw" -o lib.c -H "${name%-lib}.h" --gir Lib-1.0.gir \
				&& g-ir-compiler Lib-1.0.gir -o Lib-1.0.typelib \
				&& gcc "${cflags[@]}" -I. -c lib.c -o lib.o \
				&& gcc "${cflags[@]}" -I. consumer.c lib.o -o consumer "${libs[@]}") > "${dir}/build.log" 2>&1
			then
				echo "examples/${name}: library build failed:" >&2
				cat "${dir}/build.log" >&2
				status=1
				continue
			fi
			built=$((built + 1))
			if run_and_compare "${dir}" "${dir}/consumer"
			then
				ran=$((ran + 1))
			else
				echo "examples/${name}: output differs" >&2
				status=1
			fi
			continue
		fi

		if [[ -f "${dir}/tallow.yaml" ]]
		then
			# a project: every target, then its tests, then the program
			if ! (cd "${dir}" \
				&& XDG_CACHE_HOME="${dir}/.cache" "${tallow}" build --std "${std}" \
				&& XDG_CACHE_HOME="${dir}/.cache" "${tallow}" test --std "${std}") > "${dir}/build.log" 2>&1
			then
				echo "examples/${name}: tallow build / tallow test of the project failed:" >&2
				cat "${dir}/build.log" >&2
				status=1
				continue
			fi
			built=$((built + 1))
			if run_and_compare "${dir}" "${dir}/build/${name}"
			then
				ran=$((ran + 1))
			else
				echo "examples/${name}: output differs" >&2
				status=1
			fi
			continue
		fi

		if ! (cd "${dir}" && "${tallow}" build --std "${std}" "${name}.tlw" -o "${name}") > "${dir}/build.log" 2>&1
		then
			echo "examples/${name}: tallow build failed:" >&2
			cat "${dir}/build.log" >&2
			status=1
			continue
		fi
		built=$((built + 1))
		if [[ ! -f "${dir}/test.display" ]]
		then
			if run_and_compare "${dir}" "${dir}/${name}"
			then
				ran=$((ran + 1))
			else
				echo "examples/${name}: output differs" >&2
				status=1
			fi
		fi
	done

	if [[ ${status} -eq 0 ]]
	then
		echo "  TEST    examples: ${built} built, ${ran} run and matched, ${skipped} skipped"
	fi
	return "${status}"
}

check_examples "$@"
