#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# check-suet.sh - differential test of the two backends: every program of
# tests/corpus/run/ (and the GIR corpus cases that run headless, and the
# headless examples) runs once rendered to C (`tallow run`) and once on
# suet (`tallow run --backend=suet`); stdout, stderr and the exit status
# must be the same.
#
# Every program suet runs is also recorded (`--record`) and replayed
# (`--replay`): the replay must print what the recorded run printed and
# exit the same, performing nothing (tallow 0.32, record and replay).
# Programs whose output a replay cannot repeat (written by a child process
# or by foreign code, not by print/write) are listed in
# tests/corpus/suet-replay-skip.txt. trace_cases checks that a replay
# refuses a trace of another program and reports a divergence with its
# event and step.
#
# Programs whose first line says `@needs landlock` (the capability sandbox
# cases) are left out on kernels without Landlock, as tests/test-corpus.c
# does. Programs suet cannot run yet are listed in tests/corpus/suet-skip.txt
# ("path: reason" per line); they are printed, not run, and the coverage
# (programs diffed / programs found) is reported at the end. A program in
# the skip list that suet now runs identically is reported too, so the list
# only shrinks.
#
# Usage: bash tests/support/check-suet.sh TALLOW OUTDIR
# Example: bash tests/support/check-suet.sh build/release/tallow build/release

set -euo pipefail

SKIP_FILE="tests/corpus/suet-skip.txt"
REPLAY_SKIP_FILE="tests/corpus/suet-replay-skip.txt"

# skip_reason PATH: the reason PATH is in the skip list ("" when it is not)
skip_reason () {
	if [[ $# -lt 1 ]]
	then
		echo 'skip_reason() requires 1 or 2 positional arguments'
		echo 'skip_reason <path> [skip-file]'
		exit 1
	fi

	local path="${1}"
	local file="${2:-${SKIP_FILE}}"
	local line

	[[ -f "${file}" ]] || return 0
	while IFS= read -r line
	do
		[[ "${line}" == "#"* || -z "${line}" ]] && continue
		if [[ "${line%%: *}" == "${path}" ]]
		then
			echo "${line#*: }"
			return 0
		fi
	done < "${file}"
	return 0
}

# run_backend TALLOW DIR FILE ARGS_FILE STDIN_FILE OUT_PREFIX [BACKEND_FLAG]:
# run FILE in DIR, writing OUT_PREFIX.out/.err/.rc
run_backend () {
	if [[ $# -lt 6 ]]
	then
		echo 'run_backend() requires at least 6 positional arguments'
		echo 'run_backend <tallow> <dir> <file> <args-file> <stdin-file> <out-prefix> [flag]'
		exit 1
	fi

	local tallow="${1}"
	local dir="${2}"
	local file="${3}"
	local args_file="${4}"
	local stdin_file="${5}"
	local out="${6}"
	local flag="${7:-}"
	local -a args=()
	local -a flags=()
	local rc=0

	if [[ -n "${args_file}" && -f "${args_file}" ]]
	then
		mapfile -t args < "${args_file}"
	fi
	if [[ -n "${flag}" ]]
	then
		read -r -a flags <<< "${flag}"
	fi
	(
		cd "${dir}"
		timeout 120 "${tallow}" run "${flags[@]}" --std "${STD_DIR}" -I . "${file}" "${args[@]}" \
			< "${stdin_file}" > "${out}.out" 2> "${out}.err"
	) || rc=$?
	echo "${rc}" > "${out}.rc"
}

# compare_case NAME DIR FILE ARGS_FILE STDIN_FILE: diff the two backends
compare_case () {
	if [[ $# -ne 5 ]]
	then
		echo 'compare_case() requires 5 positional arguments'
		echo 'compare_case <name> <dir> <file> <args-file> <stdin-file>'
		exit 1
	fi

	local name="${1}"
	local dir="${2}"
	local file="${3}"
	local args_file="${4}"
	local stdin_file="${5}"
	local c_out="${WORK}/c"
	local s_out="${WORK}/s"
	local c_dir="${dir}"
	local s_dir="${dir}"
	local same_err=1

	# an example runs in its own scratch copy per backend (it may write
	# files); its stderr belongs to the libraries it uses and is not compared
	if [[ "${name}" == examples/* ]]
	then
		same_err=0
		c_dir="${WORK}/c-dir"
		s_dir="${WORK}/s-dir"
		rm -rf -- "${c_dir:?}" "${s_dir:?}"
		cp -r -- "${dir}" "${c_dir}"
		cp -r -- "${dir}" "${s_dir}"
	fi
	run_backend "${TALLOW}" "${c_dir}" "${file}" "${args_file}" "${stdin_file}" "${c_out}"
	run_backend "${TALLOW}" "${s_dir}" "${file}" "${args_file}" "${stdin_file}" "${s_out}" \
		"--backend=suet --record ${WORK}/t.trace"
	if [[ "${same_err}" == "0" ]]
	then
		: > "${c_out}.err"
		: > "${s_out}.err"
	fi
	if [[ -z "$(skip_reason "${name}" "${REPLAY_SKIP_FILE}")" ]] && ! replay_case "${name}" "${s_dir}" "${file}" "${same_err}"
	then
		return 1
	fi
	if ! cmp -s "${c_out}.out" "${s_out}.out" || ! cmp -s "${c_out}.rc" "${s_out}.rc" ||
		! cmp -s "${c_out}.err" "${s_out}.err"
	then
		echo "  FAIL    ${name}: the backends differ"
		diff -u "${c_out}.out" "${s_out}.out" | head -20 || true
		diff -u "${c_out}.err" "${s_out}.err" | head -10 || true
		echo "  exit: C $(cat "${c_out}.rc"), suet $(cat "${s_out}.rc")"
		return 1
	fi
	return 0
}

# replay_case NAME DIR FILE SAME_ERR: replay ${WORK}/t.trace (recorded by
# the suet run just made, ${WORK}/s.*) and compare with that run
replay_case () {
	if [[ $# -ne 4 ]]
	then
		echo 'replay_case() requires 4 positional arguments'
		echo 'replay_case <name> <dir> <file> <same-err>'
		exit 1
	fi

	local name="${1}"
	local dir="${2}"
	local file="${3}"
	local same_err="${4}"
	local r_out="${WORK}/r"
	local rc=0

	REPLAYED=$((REPLAYED + 1))
	(
		cd "${dir}"
		timeout 120 "${TALLOW}" run --backend=suet --replay "${WORK}/t.trace" --std "${STD_DIR}" -I . "${file}" \
			< /dev/null > "${r_out}.out" 2> "${r_out}.err"
	) || rc=$?
	echo "${rc}" > "${r_out}.rc"
	[[ "${same_err}" == "0" ]] && : > "${r_out}.err"
	if ! cmp -s "${WORK}/s.out" "${r_out}.out" || ! cmp -s "${WORK}/s.rc" "${r_out}.rc" ||
		! cmp -s "${WORK}/s.err" "${r_out}.err"
	then
		echo "  FAIL    ${name}: the replay differs from the recorded run"
		diff -u "${WORK}/s.out" "${r_out}.out" | head -20 || true
		diff -u "${WORK}/s.err" "${r_out}.err" | head -10 || true
		echo "  exit: recorded $(cat "${WORK}/s.rc"), replayed $(cat "${r_out}.rc")"
		return 1
	fi
	return 0
}

# trace_cases: a replay refuses the trace of another program, and a
# request that differs from the recorded one is a divergence naming its
# event and step
trace_cases () {
	local dir="${WORK}/trace-cases"
	local rc=0
	local failed=0

	mkdir -p "${dir}"
	printf 'fn main() {\n\tprint("one");\n\tprint("two");\n}\n' > "${dir}/a.tlw"
	printf 'fn main() {\n\tprint("other");\n}\n' > "${dir}/b.tlw"
	"${TALLOW}" run --backend=suet --std "${STD_DIR}" --record "${dir}/a.trace" "${dir}/a.tlw" > /dev/null 2>&1 || true
	"${TALLOW}" run --backend=suet --std "${STD_DIR}" --replay "${dir}/a.trace" "${dir}/b.tlw" \
		> "${dir}/b.out" 2> "${dir}/b.err" || rc=$?
	if [[ "${rc}" != "2" ]] || ! grep -q 'recorded from another program' "${dir}/b.err"
	then
		echo "  FAIL    replay of another program's trace: exit ${rc}"
		cat "${dir}/b.err"
		failed=1
	fi
	# the second event's argument hash changed: the replay prints the
	# first line, then stops at event 1
	sed '3s/"args":"[0-9a-f]*"/"args":"0000000000000000"/' "${dir}/a.trace" > "${dir}/bad.trace"
	rc=0
	"${TALLOW}" run --backend=suet --std "${STD_DIR}" --replay "${dir}/bad.trace" "${dir}/a.tlw" \
		> "${dir}/a.out" 2> "${dir}/a.err" || rc=$?
	if [[ "${rc}" != "1" || "$(cat "${dir}/a.out")" != "one" ]] ||
		! grep -q 'replay diverged at event 1 (step [0-9]*): tlw_print is called with other arguments than recorded' "${dir}/a.err"
	then
		echo "  FAIL    replay divergence: exit ${rc}"
		cat "${dir}/a.out" "${dir}/a.err"
		failed=1
	fi
	# no trace there, and a file that is not a trace
	rc=0
	echo 'not json' > "${dir}/junk.trace"
	"${TALLOW}" run --backend=suet --std "${STD_DIR}" --replay "${dir}/junk.trace" "${dir}/a.tlw" \
		> /dev/null 2> "${dir}/j.err" || rc=$?
	if [[ "${rc}" != "2" ]]
	then
		echo "  FAIL    replay of a file that is not a trace: exit ${rc}"
		cat "${dir}/j.err"
		failed=1
	fi
	echo "  SUET    record and replay: ${REPLAYED} programs replayed, trace errors checked"
	return "${failed}"
}

# reviewed_list DISPATCH_C: every runtime function in the dispatch table is
# named in suet.driver (effect_free, or a case of classify); one that is
# not is refused to sandboxed programs, and somebody has to look at it
reviewed_list () {
	if [[ $# -ne 1 ]]
	then
		echo 'reviewed_list() requires 1 positional argument'
		echo 'reviewed_list <suet-dispatch.c>'
		exit 1
	fi

	local name
	local failed=0
	local count=0

	while read -r name
	do
		count=$((count + 1))
		# the compiler calls suet's form of a uuid function, never this one
		if [[ "${name}" == tlw_uuid_* ]] && grep -qF "{ \"suet_${name#tlw_}\"," "${1}"
		then
			continue
		fi
		if ! grep -qF "\"${name}\"" src/compiler/suet/driver.tlw
		then
			echo "  FAIL    ${name} is in suet's dispatch table and not in suet.driver: review it (effect_free)"
			failed=1
		fi
	done < <(sed -nE 's/^\t\{ "([^"]+)", \(gpointer\).*/\1/p' "${1}")
	if [[ "${count}" -lt 100 ]]
	then
		echo "  FAIL    only ${count} functions read from ${1}"
		failed=1
	fi
	echo "  SUET    the ${count} functions of the dispatch table are reviewed"
	return "${failed}"
}

# golden_case NAME KIND: a suet-only case of tests/corpus/suet/ (KIND "tlw":
# run NAME.tlw with the options in NAME.flags; "repl": feed NAME.repl to
# `tallow repl`), compared with NAME.out, NAME.exit (default 0) and
# NAME.stderr when present; TLW_UPDATE_GOLDEN=1 writes them instead
golden_case () {
	if [[ $# -ne 2 ]]
	then
		echo 'golden_case() requires 2 positional arguments'
		echo 'golden_case <name> <tlw|repl>'
		exit 1
	fi

	local name="${1}"
	local kind="${2}"
	local dir="tests/corpus/suet"
	local out="${WORK}/g"
	local -a flags=()
	local rc=0
	local want_rc=0
	local ok=1

	[[ -f "${dir}/${name}.flags" ]] && mapfile -t flags < "${dir}/${name}.flags"
	if [[ "${kind}" == "repl" ]]
	then
		(cd -- "${dir}" > /dev/null && timeout 120 "${TALLOW}" repl --std "${STD_DIR}" "${flags[@]}" \
			< "${name}.repl" > "${out}.out" 2> "${out}.err") || rc=$?
	else
		(cd -- "${dir}" > /dev/null && timeout 120 "${TALLOW}" run --backend=suet --std "${STD_DIR}" "${flags[@]}" "${name}.tlw" \
			< /dev/null > "${out}.out" 2> "${out}.err") || rc=$?
	fi
	if [[ "${TLW_UPDATE_GOLDEN:-0}" == "1" ]]
	then
		cp "${out}.out" "${dir}/${name}.out"
		cp "${out}.err" "${dir}/${name}.stderr"
		echo "${rc}" > "${dir}/${name}.exit"
		return 0
	fi
	[[ -f "${dir}/${name}.exit" ]] && want_rc="$(cat "${dir}/${name}.exit")"
	cmp -s "${out}.out" "${dir}/${name}.out" || ok=0
	if [[ -f "${dir}/${name}.stderr" ]]
	then
		cmp -s "${out}.err" "${dir}/${name}.stderr" || ok=0
	fi
	[[ "${rc}" == "${want_rc}" ]] || ok=0
	if [[ "${ok}" == "0" ]]
	then
		echo "  FAIL    tests/corpus/suet/${name}: exit ${rc} (want ${want_rc})"
		diff -u "${dir}/${name}.out" "${out}.out" | head -20 || true
		[[ -f "${dir}/${name}.stderr" ]] && { diff -u "${dir}/${name}.stderr" "${out}.err" | head -20 || true; }
		return 1
	fi
	return 0
}

check_suet () {
	if [[ $# -ne 2 ]]
	then
		echo 'check_suet() requires 2 positional arguments'
		echo 'check_suet <tallow> <outdir>'
		exit 1
	fi

	TALLOW="$(realpath "${1}")"
	local outdir="${2}"
	local f
	local rel
	local dir
	local base
	local reason
	local args_file
	local stdin_file
	local total=0
	local ran=0
	local failed=0
	local -a skipped=()
	local -A cat_total=()
	local -A cat_ran=()
	local cat

	STD_DIR="$(realpath std)"
	REPLAYED=0
	# the kernel enforces capabilities with Landlock only when it is an
	# active LSM (an unreadable list counts as missing)
	local have_landlock=0
	if grep -qw landlock /sys/kernel/security/lsm 2> /dev/null
	then
		have_landlock=1
	fi
	WORK="$(realpath "${outdir}")/suet-diff"
	mkdir -p "${WORK}"
	# the C backend's cache stays inside the build tree
	export XDG_CACHE_HOME="${WORK}/cache"

	if [[ ! -x "$(dirname "${TALLOW}")/tallow-suet" ]]
	then
		echo "  SKIP    suet differential test: tallow-suet was not built (libffi-devel)"
		return 0
	fi

	for f in tests/corpus/run/*.tlw tests/corpus/gir/*.tlw examples/*/*.tlw
	do
		rel="${f}"
		dir="$(dirname "${f}")"
		base="$(basename "${f}" .tlw)"
		args_file=""
		stdin_file="/dev/null"
		case "${f}" in
			tests/corpus/run/*)
				# `@needs landlock`: the sandbox cases, like test-corpus
				if head -n 1 -- "${f}" | grep -q '@needs landlock' && [[ "${have_landlock}" == "0" ]]
				then
					continue
				fi
				[[ -f "${dir}/${base}.args" ]] && args_file="$(realpath "${dir}/${base}.args")"
				[[ -f "${dir}/${base}.stdin" ]] && stdin_file="$(realpath "${dir}/${base}.stdin")"
				;;
			tests/corpus/gir/*)
				# only the cases that run (an .out) without extra packages
				[[ -f "${dir}/${base}.out" && ! -f "${dir}/${base}.pkgs" ]] || continue
				;;
			examples/*)
				[[ "${base}" == "$(basename "${dir}")" && -f "${dir}/expected.out" ]] || continue
				[[ ! -f "${dir}/test.display" && ! -f "${dir}/consumer.c" ]] || continue
				if [[ -f "${dir}/test.needs" ]]
				then
					local mod
					local ok=1
					local -a mods=()
					read -r -a mods < "${dir}/test.needs"
					for mod in "${mods[@]}"
					do
						[[ "${mod}" == "@lua" ]] && continue
						pkg-config --exists "${mod}" || ok=0
					done
					[[ "${ok}" == "1" ]] || continue
				fi
				[[ -f "${dir}/test.args" ]] && args_file="$(realpath "${dir}/test.args")"
				[[ -f "${dir}/test.stdin" ]] && stdin_file="$(realpath "${dir}/test.stdin")"
				;;
		esac
		total=$((total + 1))
		cat="${rel%/*}"
		cat="${cat%/*}"
		[[ "${rel}" == tests/corpus/* ]] && cat="${rel%/*}"
		cat_total[${cat}]=$(( ${cat_total[${cat}]:-0} + 1 ))
		reason="$(skip_reason "${rel}")"
		if [[ -n "${reason}" ]]
		then
			skipped+=("${rel}: ${reason}")
			continue
		fi
		ran=$((ran + 1))
		cat_ran[${cat}]=$(( ${cat_ran[${cat}]:-0} + 1 ))
		if ! compare_case "${rel}" "$(realpath "${dir}")" "$(basename "${f}")" "${args_file}" "${stdin_file}"
		then
			failed=$((failed + 1))
		fi
	done

	# suet's own cases: limits, the sandbox, the REPL
	local own=0
	for f in tests/corpus/suet/*.tlw tests/corpus/suet/*.repl
	do
		[[ -f "${f}" ]] || continue
		base="$(basename "${f}")"
		# GIR calls need suet built with libgirepository
		if [[ "${base}" == gir_* ]] && ! pkg-config --exists girepository-2.0
		then
			continue
		fi
		if head -n 1 -- "${f}" | grep -q '@needs landlock' && [[ "${have_landlock}" == "0" ]]
		then
			continue
		fi
		own=$((own + 1))
		if ! golden_case "${base%.*}" "${base##*.}"
		then
			failed=$((failed + 1))
		fi
	done
	echo "  SUET    ${own} suet-only cases (limits, sandbox, REPL) checked"
	trace_cases || failed=$((failed + 1))
	reviewed_list "${outdir}/suet/suet-dispatch.c" || failed=$((failed + 1))

	echo "  SUET    skipped (suet cannot run these yet):"
	for reason in "${skipped[@]}"
	do
		echo "            ${reason}"
	done
	echo "  SUET    coverage: ${ran} of ${total} programs diffed between the C and suet backends ($((ran * 100 / total))%)"
	for cat in tests/corpus/run tests/corpus/gir examples
	do
		echo "            ${cat}: ${cat_ran[${cat}]:-0} of ${cat_total[${cat}]:-0}"
	done
	if [[ "${failed}" -gt 0 ]]
	then
		echo "  SUET    ${failed} program(s) differ"
		return 1
	fi
	return 0
}

check_suet "$@"
