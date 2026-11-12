# Building the tallow tree

```bash
make -j8                         # runtime, stage1 (gcc on bootstrap/), stage2 tallow -> build/release/
make tests                       # hermetic suite, must pass with zero warnings
make DEBUG=1 SANITIZE=1 tests    # ASan/UBSan + leak checks -> build/debug-sanitize/
make bootstrap-check             # stage2 == stage3 C
make regen-bootstrap             # verified stage3 C -> bootstrap/tallowc.c
make GIR=1 gir                   # TallowRt-1.0 + Tallow-1.0 GIRs and typelibs
make GCCJIT=0                    # libtallow without libgccjit (gcc backend only)
make install PREFIX=$HOME/.local
make install-skills              # this skill -> ~/.agents/skills/tallow (+ links); SKILLS_LINK=1 symlinks
make examples                    # build examples/, run headless ones vs expected.out
make list-packages | check-deps | show-config | help
```
Clean then build in sequence: `make clean && make -j8` (never `make -j clean all`).

| Path | What |
|------|------|
| `src/compiler/tallowc/` | the compiler (Tallow) |
| `bootstrap/` | `tallowc.c`: the compiler's generated C, stage 1 source (never hand-edit) |
| `src/runtime/` | libtallow-rt (`tallow-rt.h`) |
| `src/compiler/libtallow/`, `src/libtallow/` | libtallow-1.0: Tallow entry (`lib.tlw`, rendered `-H`) + GObject layer (`tallow.h`) |
| `std/tallow/` | prelude + std modules |
| `tests/` | `test-check.c`, `test-cli.c`, `test-corpus.c`, `test-robustness.c`, `runtime/`, `libtallow/`; `corpus/{run,leaks,errors,lowering,gir,explain,fmt}`; `support/*.sh` |
| `docs/` | org-mode docs; `reference/lowering.org` is the contract |
| `skills/tallow/` | this skill |

Packages (Fedora): core `gcc make pkgconf-pkg-config glib2-devel kernel-headers ShellCheck`; GIR `gobject-introspection-devel`; async `libdex-devel`; Lua `lua-devel lua-lgi luajit-devel`; embedding `libgccjit-devel`; extras `libffi-devel gtk4-devel`; tooling `lcov american-fuzzy-lop valgrind`. Report missing ones; never install on the host without asking.

Workflow: worktree under `trees/<name>`, Conventional Commits, docs + tests + skill in the same commit.
