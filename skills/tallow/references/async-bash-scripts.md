# Async, bash features, scripts and tests

## Async (0.7.0, needs libdex-devel)

```tallow
async fn fetch_names(dir: borrow Gio.File) -> own [str] ! GError {
	let it = await dir.enumerate_children_async("standard::name", .none)?;
	var out: [str] = [];
	for info in await it.next_files_async(64)? { out.push(info.get_name().dup()); }
	return out;
}
fn main() -> int {
	match block(fetch_names(Gio.File.new_for_path("."))) {
		ok n => print("${n.len()}"),
		err e => { printerr(e.message); return 1; }
	}
	return 0;
}
```
`async fn` → `DexFuture *`; `await` → `dex_await_*` in a fiber; any GIO `_async/_finish` pair is awaitable; `block(fut)` only outside async fns (E0805); `await` only inside (E0804).

## Commands and pipelines (0.8.0)

```tallow
let head = $(git -C ${repo} rev-parse --short HEAD)?;    /* value: own str ! GError */
$(git diff --quiet) || $(git commit -am "snap")?;        /* status: bool */
let files = $(rg -l TODO ${dir} | sort)?.lines();        /* pipeline, pipefail */
$(make tests) > "build.log" 2>&1 ?;
let p = $(make lint).proc();                             /* Proc { status, stdout, stderr } */
```
Each `${x}` is one argv entry (no word splitting, no `/bin/sh`). Nonzero exit in value position is a `TLW_ERROR_COMMAND` error with stderr.

## Globs and heredocs (0.8.0)

```tallow
for f in glob"${notes}/**/*.org" { print(f.get_basename()); }
let text = """
	name: ${name}
	""";                        /* margin = closing-quote indent, stripped */
```

## Scripts (0.8.0)

First line `#!/usr/bin/env -S tallow run`; `chmod +x`. `tallow run file.tlw args` caches the binary in `$XDG_CACHE_HOME/tallow/run/` keyed by source hash, imports, compiler version and flags.

## test blocks (0.8.0)

```tallow
test "split keeps empty fields" {
	let p = "a,,b".split(",");
	assert(p.len() == 3);
}
```
`tallow test PATHS [-p /module/name] [--tap]` renders tests as GTest cases. Bodies may use `?`.
