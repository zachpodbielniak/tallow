# Building the tallow tree

```bash
make -j8                         # runtime, tallow0, stage1/stage2 tallow -> build/release/
make tests                       # hermetic suite, must pass with zero warnings
make DEBUG=1 SANITIZE=1 tests    # ASan/UBSan + leak checks -> build/debug-sanitize/
make bootstrap-check             # stage2 == stage3 C (0.2.0+)
make GIR=1 gir                   # TallowRt-1.0.gir + typelib
make install PREFIX=$HOME/.local
make install-skills              # this skill -> ~/.agents/skills/tallow (+ links); SKILLS_LINK=1 symlinks
make list-packages | check-deps | show-config | help
```
Clean then build in sequence: `make clean && make -j8` (never `make -j clean all`).

| Path | What |
|------|------|
| `stage0/` | tallow0 (C): lexer, parser, check, emit, main |
| `compiler/tallowc/` | the self-hosted compiler (Tallow, subset-only until 0.11) |
| `runtime/` | libtallow-rt (`tallow-rt.h`) |
| `std/tallow/` | prelude + std modules |
| `tests/` | `stage0/`, `runtime/` units; `corpus/{run,leaks,errors,lowering}`; `support/*.sh` |
| `docs/` | org-mode docs; `reference/lowering.org` is the contract |
| `skills/tallow/` | this skill |

Packages (Fedora): core `gcc make pkgconf-pkg-config glib2-devel ShellCheck`; GIR `gobject-introspection-devel`; async `libdex-devel`; LSP `json-glib-devel`; Lua `lua-devel lua-lgi luajit-devel`; extras `libffi-devel gtk4-devel`; tooling `lcov american-fuzzy-lop valgrind`. Report missing ones; never install on the host without asking.

Workflow: worktree under `trees/<name>`, Conventional Commits, docs + tests + skill in the same commit.
