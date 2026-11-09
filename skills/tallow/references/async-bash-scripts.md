# Async, bash features, scripts and tests

## Async (0.7.0, needs libdex-devel)

See language.md "Async". `async fn f(..) -> T`, `await` inside, `block(f(x))?` outside, GIO `x.foo_async(..)`.

## Commands and pipelines (0.8.0)

```tallow
let head = $(git -C ${repo} rev-parse --short HEAD)?;    /* value: own str, fallible */
if $(git diff --quiet) { .. }                            /* status: bool (also &&, ||, !) */
$(git commit -am "snap")?;                               /* fallible, output discarded */
let files = $(rg -l TODO ${dir} | sort)?.lines();        /* pipeline, pipefail */
$(make tests > build.log 2>&1)?;                         /* redirections go inside */
let p = $(make lint).proc();                             /* p.status() p.stdout() p.stderr() */
```
Each `${x}` is one argv entry (no word splitting, no `/bin/sh`). Quotes: `'lit'`, `"text ${x}"` (escapes `\" \\ \$` only). Value position: stdout minus trailing newlines; nonzero exit = `TLW_ERROR_COMMAND` with stderr (E0416 without `?`/match). Stages run one after another (whole stdout feeds the next). Runtime: `tlw_cmd_*` in `tlw-sh.h`.

## Globs and heredocs (0.8.0)

```tallow
for f in glob"${notes}/**/*.org" { print(f.basename()); }   /* own [str] paths, sorted */
let text = """
	name: ${name}
	""";                        /* margin = closing-quote indent, stripped */
```

## Scripts (0.8.0)

First line `#!/usr/bin/env -S tallow run`; `chmod +x`. `tallow run file.tlw args` caches the binary in `$XDG_CACHE_HOME/tallow/run/HASH/` (SHA-256 of all sources + compiler version); returns the program's status; `--rebuild`.

## test blocks (0.8.0)

```tallow
test "split keeps empty fields" {
	let p = "a,,b".split(",");
	assert(p.len() == 3);
}
```
`tallow test PATHS [-p /module/name] [--tap]` builds the root module's tests as GTest cases `/module/title` (keep-going; status nonzero on failure). Test bodies may use `?`; `assert` fails just that test. Normal builds check but skip tests; `render --test` shows the runner C.
