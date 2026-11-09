# Releasing (versioning policy)

Version: `VERSION_MAJOR/MINOR/MICRO` in `config.mk`; annotated tag `vX.Y.Z` on the commit that sets it; pushed with the tag.

- **Micro +1:** any landing that changes the build (fix, small feature, refactor). Docs/tests/tooling-only: no bump.
- **Minor +1 (micro 0):** a roadmap milestone (`docs/roadmap.org` assigns the number), a new subsystem, or any incompatibility (syntax/semantics, lowering contract, CLI, runtime ABI, GIR API).
- **Major:** only with the maintainer's explicit approval.
- One bump per landing (the highest kind it contains). `API_VERSION`/soname are separate.

```bash
git merge --no-ff --no-commit feat/x
$EDITOR config.mk                                     # bump
make clean && make -j8 && make tests                  # + bootstrap-check, GIR=1 gir
make regen-bootstrap                                  # when the compiler's output changed; commit bootstrap/
git commit                                            # message names the version
git tag -a vX.Y.Z -m 'vX.Y.Z'
git push origin master vX.Y.Z
```
Working directly on master: bump in the change's own commit, tag it, push with the tag. Never move or delete a pushed tag; fix a broken release with the next micro. Long opt-in suites run after tagging; each fix they need is its own tagged micro.
