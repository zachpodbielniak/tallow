# Bootstrap

| Stage | Built by | Output |
|-------|----------|--------|
| 0 | gcc from `stage0/*.c` | `tallow0` |
| 1 | tallow0 from `compiler/` (after 0.11: gcc from `bootstrap/tallowc.c`) | `stage1/tallow` |
| 2 | stage 1 from `compiler/` | `stage2/tallow` (installed) |
| 3 | stage 2 from `compiler/` | `stage3/tallowc.c` (C only) |

- **Fixpoint:** `stage2/tallowc.c` and `stage3/tallowc.c` must be byte-identical (`make bootstrap-check`, also in `make tests` from 0.2.0). A difference means nondeterminism (map iteration order, pointer values, uninitialised memory) or a stage-1 miscompile.
- **Subset rule:** until 0.11.0 `compiler/` may use only tallow0's subset. New features are *implemented* in `compiler/` first and *used* by it only after retirement.
- **Retirement (0.11.0):** `make regen-bootstrap` copies a verified stage 3 to `bootstrap/tallowc.c`; the Makefile then builds stage 1 from it; `stage0/` is removed. Later changes that the checked-in C cannot compile land in two steps: implement, regenerate `bootstrap/`, then use.
