# Bootstrap

| Stage | Built by | Output |
|-------|----------|--------|
| 1 | gcc from `bootstrap/tallowc.c` (checked-in generated C) | `stage1/tallow` |
| 2 | stage 1 from `src/compiler/` | `stage2/tallow` (installed) |
| 3 | stage 2 from `src/compiler/` | `stage3/tallowc.c` (C only) |

- **Fixpoint:** `stage2/tallowc.c` and `stage3/tallowc.c` must be byte-identical (`make bootstrap-check`, also run by `make tests`). A difference means nondeterminism (map iteration order, pointer values, uninitialised memory) or a stage-1 miscompile.
- **`make regen-bootstrap`:** builds stages 1-3, requires the fixpoint, copies stage 3 to `bootstrap/tallowc.c`. Never hand-edit that file; review its diff like a golden.
- **When to regenerate:** before `src/compiler/` uses a construct the checked-in C cannot compile, and before tagging a release whose compiler output changed.
- **Two-step changes:** (1) implement the construct using only what `bootstrap/` already compiles, land it with tests/docs, `make regen-bootstrap`, commit; (2) use it in `src/compiler/`. Skipping (1) fails at stage 1 with an ordinary diagnostic.
- **History:** until 0.11.0 stage 1 was built by `tallow0`, a C compiler for the stage-0 subset under `stage0/` (see subset.md). It was retired in 0.11.0 and survives in git history and the `v0.10.0` tag.
