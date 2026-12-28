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

`tallow --version` names the commit: stage 2 is `stage2/tallowc.o` linked with `stage2/build-info.o` (`tlw_build_git_sha`, rewritten only when `git rev-parse --short HEAD` changes; `-DTLW_GIT_SHA=tlw_build_git_sha -include stage2/build-info.h`), so a new commit relinks tallow without recompiling it (0.32.3; before, merges left the old hash). The hash is never in generated C, so the fixpoint is unaffected; stage 1 keeps the plain `-D`. `check-build.sh` checks it.

## macOS

`config.mk` sets `DARWIN=1` from `uname`; nothing is passed. Needs the Command Line Tools (`gcc` is Apple's clang) and Homebrew's `make` (run `gmake`), `pkgconf glib gobject-introspection gmp mpfr`; for the tests also `bash` (macOS has 3.2), `coreutils` (`timeout`: put `$(brew --prefix coreutils)/libexec/gnubin` on `PATH`) and `shellcheck`. Libraries are `.dylib`.

- Generated C must be clean under gcc **and** clang with the same flags; there is no `-Wno-*`. When clang reports something, change the emitter and pin it in `tests/corpus/lowering/c_warnings.tlw`. Another library's headers are not ours to fix (GTK's repeat typedefs, which clang reports under `-std=gnu89` as `-Wtypedef-redefinition`): the corpus runner includes the packages of a case's `.pkgs` with `-isystem`, never tallow's own headers.
- `tlw_self_exe()` (`tlw-io.h`) is the running program's file, links resolved: `/proc/self/exe` on Linux, dyld plus `realpath()` on macOS. Never read `/proc/self/exe` directly.
- The kernel sandbox (Landlock, seccomp) does not exist there: see [safety.md](safety.md#the-sandbox-on-macos).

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
