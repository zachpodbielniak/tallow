#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# check-skill.sh - validate the /tallow skill bundle: frontmatter, local
# links, size guidance, and an install/uninstall round trip into a
# temporary HOME (nothing outside the build tree is touched).
#
# Usage: bash tests/support/check-skill.sh
# Example: make tests

set -euo pipefail

root="$(CDPATH='' cd -- "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
skill="${root}/skills/tallow"

fail () {
	echo "check-skill: $*" >&2
	exit 1
}

check_frontmatter () {
	local file="${skill}/SKILL.md"
	[[ -f "${file}" ]] || fail "missing ${file}"
	[[ "$(head -n1 "${file}")" == "---" ]] || fail "SKILL.md must start with --- frontmatter"
	grep -qx 'name: tallow' "${file}" || fail "frontmatter name must be exactly 'tallow'"
	grep -q '^description: ' "${file}" || fail "frontmatter needs a description"
	local lines
	lines="$(wc -l < "${file}")"
	[[ ${lines} -le 500 ]] || fail "SKILL.md is ${lines} lines (guidance: <= 500)"
	local section
	for section in '## When to Use' '## Instructions' '## Output Format' '## Examples' '## Constraints'
	do
		grep -q "^${section}" "${file}" || fail "SKILL.md lacks '${section}'"
	done
}

check_links () {
	local file
	local link
	for file in "${skill}"/SKILL.md "${skill}"/references/*.md
	do
		[[ -f "${file}" ]] || continue
		while IFS= read -r link
		do
			[[ "${link}" == http* ]] && continue
			[[ -e "$(dirname "${file}")/${link%%#*}" ]] || fail "${file#"${root}"/}: broken link ${link}"
		done < <(grep -oE '\]\(([^)#[:space:]]*[./][^)#[:space:]]*)(#[^)]*)?\)' "${file}" | sed -E 's/^\]\(//; s/\)$//')
	done
	for file in "${skill}"/references/*.md
	do
		[[ -f "${file}" ]] || continue
		local n
		n="$(wc -l < "${file}")"
		[[ ${n} -le 200 ]] || fail "${file#"${root}"/} is ${n} lines (guidance: <= 200)"
	done
}

check_install () {
	local home
	home="$(mktemp -d "${root}/build/skill-home.XXXXXX")"
	make -s -C "${root}" install-skills HOME="${home}" AGENTS_HOME="${home}/.agents" \
		CLAUDE_DIR="${home}/.claude" GROK_DIR="${home}/.grok" > /dev/null
	[[ -f "${home}/.agents/skills/tallow/SKILL.md" ]] || fail "install-skills did not copy the bundle"
	[[ -L "${home}/.claude/skills/tallow" ]] || fail "install-skills did not link ~/.claude/skills/tallow"
	[[ -f "${home}/.claude/skills/tallow/SKILL.md" ]] || fail "the Claude link does not resolve"
	make -s -C "${root}" uninstall-skills HOME="${home}" AGENTS_HOME="${home}/.agents" \
		CLAUDE_DIR="${home}/.claude" GROK_DIR="${home}/.grok" > /dev/null
	[[ ! -e "${home}/.agents/skills/tallow" ]] || fail "uninstall-skills left the bundle behind"
	rm -rf "${home}"
}

check_frontmatter
check_links
check_install
echo "  TEST    /tallow skill: frontmatter, links, install round trip"
