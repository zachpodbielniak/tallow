# SPDX-License-Identifier: AGPL-3.0-or-later
#
# rules.mk - reusable compile, link, bootstrap, test and install recipes.

# ---------------------------------------------------------------------------
# Objects
# ---------------------------------------------------------------------------

$(OBJDIR)/src/runtime/%.o: src/runtime/%.c
	@$(MKDIR_P) $(dir $@)
	@echo "  CC      $<"
	$(Q)$(CC) $(CFLAGS) -DTALLOW_RT_COMPILATION -c $< -o $@

# the gdb pretty-printers ride in the runtime's .debug_gdb_scripts section
$(OBJDIR)/src/runtime/tlw-gdb.o: src/gdb/tallow_gdb.py
$(OBJDIR)/src/runtime/tlw-gdb.o: CFLAGS += -DTLW_GDB_SCRIPT_FILE=\"$(CURDIR)/src/gdb/tallow_gdb.py\"

$(OBJDIR)/tests/%.o: tests/%.c
	@$(MKDIR_P) $(dir $@)
	@echo "  CC      $<"
	$(Q)$(CC) $(CFLAGS) -Itests/support -Isrc/libtallow -DTLW_TEST_SRCDIR=\"$(CURDIR)\" \
		-DTLW_TEST_OUTDIR=\"$(CURDIR)/$(OUTDIR)\" -DTLW_TEST_SANITIZE=$(SANITIZE) \
		-c $< -o $@

# ---------------------------------------------------------------------------
# Runtime library
# ---------------------------------------------------------------------------

$(RT_STATIC): $(RT_OBJS)
	@echo "  AR      $@"
	$(Q)rm -f $@
	$(Q)$(AR) rcs $@ $^

$(RT_SHARED): $(RT_OBJS)
	@echo "  LD      $@"
	$(Q)$(CC) -shared $(call ld_soname,$(RT_NAME)) $(LDFLAGS) -o $@ $^ $(LDFLAGS_DEPS)
	$(Q)ln -sf $(call shlib,$(RT_NAME)) $(OUTDIR)/$(call shlib_soname,$(RT_NAME))

# ---------------------------------------------------------------------------
# libtallow: the compiler as a GObject library
# ---------------------------------------------------------------------------

# libtallow and libtallow-suet find libtallow-rt beside themselves: a host
# that links only them (its own rpath or RUNPATH does not cover the
# libraries they need) still loads the runtime of the same tree or libdir
RPATH_ORIGIN := -Wl,-rpath,$(LD_ORIGIN)

# one render writes both files: a grouped target, so a missing header
# re-renders instead of being taken as made (-j builds compiled the tests
# against a header that was not there). The API header is copied into the
# tree when it changed (hosts and the tests build with -Isrc/libtallow).
$(LIB_GEN_C) $(LIB_GEN_H) $(LIB_GEN_GIR) &: $(TALLOW) $(LIB_TLW) $(TALLOWC_SRCS) $(STD_SRCS)
	@$(MKDIR_P) $(dir $(LIB_GEN_C))
	@echo "  TALLOW  src/compiler/libtallow/lib.tlw"
	$(Q)$(TALLOW) render $(TALLOWC_FLAGS) --no-line src/compiler/libtallow/lib.tlw -o $(LIB_GEN_C) --public-header $(LIB_GEN_H) \
		--gir $(LIB_GEN_GIR)
	$(Q)cmp -s $(LIB_GEN_H) $(LIB_API_H) || echo "  UPDATE  $(LIB_API_H)"
	$(Q)cp $(LIB_GEN_H) $(LIB_API_H)

$(LIB_API_H): $(LIB_GEN_H)

$(OBJDIR)/libtallow/tlwlib.o: $(LIB_GEN_C)
	@$(MKDIR_P) $(dir $@)
	@echo "  CC      $<"
	$(Q)$(GEN_CC) -fPIC $(TALLOWC_DEFS) $(CFLAGS_GCCJIT) -c $< -o $@

$(LIB_SHARED): $(LIB_OBJS) $(RT_SHARED) src/libtallow/libtallow.map
	@echo "  LD      $@"
	$(Q)$(CC) -shared $(call ld_soname,$(LIB_NAME)) $(call ld_exports,src/libtallow/libtallow.map) \
		$(LDFLAGS) -o $@ $(LIB_OBJS) -L$(OUTDIR) -l$(RT_NAME) $(RPATH_ORIGIN) $(LDFLAGS_DEPS) $(LDFLAGS_GCCJIT)
	$(Q)ln -sf $(call shlib,$(LIB_NAME)) $(OUTDIR)/$(call shlib_soname,$(LIB_NAME))

# tallow-watch: a Tallow program on libtallow's GIR; in the tree it finds
# libtallow through an rpath, `make install` links it again without one
$(WATCH_GEN_C): $(TALLOW) $(WATCH_SRC) $(LIB_GEN_GIR) $(STD_SRCS)
	@$(MKDIR_P) $(dir $@)
	@echo "  TALLOW  $(WATCH_SRC)"
	$(Q)TALLOW_GIR_PATH=$(CURDIR)/$(OUTDIR)/libtallow $(TALLOW) render --std std --no-line $(WATCH_SRC) -o $@

$(WATCH_OBJS): $(WATCH_GEN_C) $(LIB_HDRS)
	@$(MKDIR_P) $(dir $@)
	@echo "  CC      $<"
	$(Q)$(GEN_CC) -Isrc/libtallow -c $< -o $@

$(WATCH): $(WATCH_OBJS) $(LIB_SHARED)
	@echo "  LD      $@"
	$(Q)$(CC) $(LDFLAGS) -o $@ $(WATCH_OBJS) -L$(OUTDIR) -l$(LIB_NAME) -l$(RT_NAME) -Wl,-rpath,$(CURDIR)/$(OUTDIR) $(LDFLAGS_DEPS)

$(LIB_PC): Makefile config.mk rules.mk
	@$(MKDIR_P) $(dir $@)
	@echo "  GEN     $@"
	$(Q){ echo "prefix=$(PREFIX)"; \
	     echo "libdir=$(LIBDIR)"; \
	     echo "includedir=$(LIBINCLUDEDIR)"; \
	     echo ""; \
	     echo "Name: $(LIB_NAME)"; \
	     echo "Description: libtallow: check, render and load Tallow programs in process"; \
	     echo "Version: $(VERSION)"; \
	     echo "Requires: glib-2.0 gobject-2.0 gmodule-2.0 $(RT_NAME)"; \
	     echo "Libs: -L\$${libdir} -l$(LIB_NAME)"; \
	     echo "Cflags: -I\$${includedir}"; } > $@

$(RT_PC): Makefile config.mk rules.mk
	@$(MKDIR_P) $(dir $@)
	@echo "  GEN     $@"
	$(Q){ echo "prefix=$(PREFIX)"; \
	     echo "libdir=$(LIBDIR)"; \
	     echo "includedir=$(RTINCLUDEDIR)"; \
	     echo ""; \
	     echo "Name: $(RT_NAME)"; \
	     echo "Description: Tallow runtime: glue every rendered Tallow program links against"; \
	     echo "Version: $(VERSION)"; \
	     echo "Requires: glib-2.0 gobject-2.0 gio-2.0"; \
	     echo "Libs: -L\$${libdir} -l$(RT_NAME) -lm"; \
	     echo "Cflags: -I\$${includedir}"; } > $@

# the -uninstalled.pc files: the same packages found in this tree (the
# headers under src/, the libraries in $(OUTDIR) with an rpath to them)
$(RT_PC_UNINST): Makefile config.mk rules.mk
	@$(MKDIR_P) $(dir $@)
	@echo "  GEN     $@"
	$(Q){ echo "prefix=$(CURDIR)"; \
	     echo "libdir=$(CURDIR)/$(OUTDIR)"; \
	     echo "includedir=$(CURDIR)/src/runtime"; \
	     echo ""; \
	     echo "Name: $(RT_NAME)"; \
	     echo "Description: Tallow runtime (uninstalled, in $(CURDIR))"; \
	     echo "Version: $(VERSION)"; \
	     echo "Requires: glib-2.0 gobject-2.0 gio-2.0"; \
	     echo "Libs: -L\$${libdir} -l$(RT_NAME) -Wl,-rpath,\$${libdir} -lm"; \
	     echo "Cflags: -I\$${includedir}"; } > $@

$(LIB_PC_UNINST): Makefile config.mk rules.mk
	@$(MKDIR_P) $(dir $@)
	@echo "  GEN     $@"
	$(Q){ echo "prefix=$(CURDIR)"; \
	     echo "libdir=$(CURDIR)/$(OUTDIR)"; \
	     echo "includedir=$(CURDIR)/src/libtallow"; \
	     echo ""; \
	     echo "Name: $(LIB_NAME)"; \
	     echo "Description: libtallow (uninstalled, in $(CURDIR))"; \
	     echo "Version: $(VERSION)"; \
	     echo "Requires: glib-2.0 gobject-2.0 gmodule-2.0 $(RT_NAME)"; \
	     echo "Libs: -L\$${libdir} -l$(LIB_NAME) -Wl,-rpath,\$${libdir}"; \
	     echo "Cflags: -I\$${includedir}"; } > $@

$(SUETLIB_PC_UNINST): Makefile config.mk rules.mk
	@$(MKDIR_P) $(dir $@)
	@echo "  GEN     $@"
	$(Q){ echo "prefix=$(CURDIR)"; \
	     echo "libdir=$(CURDIR)/$(OUTDIR)"; \
	     echo "includedir=$(CURDIR)/src/libtallow-suet"; \
	     echo ""; \
	     echo "Name: $(SUETLIB_NAME)"; \
	     echo "Description: libtallow-suet (uninstalled, in $(CURDIR))"; \
	     echo "Version: $(VERSION)"; \
	     echo "Requires: glib-2.0 gobject-2.0 $(RT_NAME)"; \
	     echo "Requires.private: $(SUET_PKGS)"; \
	     echo "Libs: -L\$${libdir} -l$(SUETLIB_NAME) -Wl,-rpath,\$${libdir}"; \
	     echo "Cflags: -I\$${includedir}"; } > $@

# ---------------------------------------------------------------------------
# suet: the bytecode VM (tallow-suet, libtallow-suet)
# ---------------------------------------------------------------------------

SUET_PKGS := libffi gmodule-2.0
ifeq ($(HAVE_GIREPO),1)
SUET_PKGS += girepository-2.0
SUET_DEFS := -DSUET_HAVE_GIREPOSITORY=1
endif
ifeq ($(DARWIN),1)
# the SDK's ffi.h tests this macro without defining it (-Wundef)
SUET_DEFS += -DFFI_GO_CLOSURES=0
endif
SUET_CFLAGS  = $(shell $(PKG_CONFIG) --cflags $(SUET_PKGS) 2>/dev/null) $(SUET_DEFS) -Isrc/suet -I$(OUTDIR)/suet
SUET_LDFLAGS = $(shell $(PKG_CONFIG) --libs $(SUET_PKGS) 2>/dev/null)

# the std modules whose C functions suet can call without looking them up
SUET_STD := std/tallow/prelude.tlw std/tallow/math.tlw std/tallow/crypto.tlw

$(SUET_DISPATCH): src/suet/gen-dispatch.sh $(SUET_STD)
	@$(MKDIR_P) $(dir $@)
	@echo "  GEN     $@"
	$(Q)bash src/suet/gen-dispatch.sh $(SUET_STD) > $@

$(OBJDIR)/suet/suet-dispatch.o: $(SUET_DISPATCH)
	@$(MKDIR_P) $(dir $@)
	@echo "  CC      $<"
	$(Q)$(CC) $(CFLAGS) -DTALLOW_RT_COMPILATION $(SUET_CFLAGS) -c $< -o $@

$(OBJDIR)/src/suet/%.o: src/suet/%.c
	@$(MKDIR_P) $(dir $@)
	@echo "  CC      $<"
	$(Q)$(CC) $(CFLAGS) $(SUET_CFLAGS) -c $< -o $@

$(SUET_GEN_C): $(TALLOW) $(SUET_TLW) $(TALLOWC_SRCS) $(STD_SRCS)
	@$(MKDIR_P) $(dir $@)
	@echo "  TALLOW  src/compiler/suet/main.tlw"
	$(Q)$(TALLOW) render $(TALLOWC_FLAGS) --no-line src/compiler/suet/main.tlw -o $@

$(OBJDIR)/suet/tallow-suet.o: $(SUET_GEN_C) src/suet/suet-rt.h
	@$(MKDIR_P) $(dir $@)
	@echo "  CC      $<"
	$(Q)$(GEN_CC) $(TALLOWC_DEFS) $(SUET_CFLAGS) -c $< -o $@

# the whole runtime is linked in (and exported) so dlsym finds any of it
$(SUET): $(SUET_OBJS) $(RT_STATIC)
	@echo "  LD      $@"
	$(Q)$(CC) $(LDFLAGS) -rdynamic -o $@ $(SUET_OBJS) $(call ld_whole,$(RT_STATIC)) \
		$(LDFLAGS_DEPS) $(SUET_LDFLAGS)

# grouped like libtallow's: tlwsuet.c and the public API header come from
# one render of api.tlw (the library); the API header is copied into the
# tree when it changed (hosts and the tests build with -Isrc/libtallow-suet)
$(SUETLIB_GEN_C) $(SUETLIB_GEN_API) &: $(TALLOW) $(SUET_TLW) $(TALLOWC_SRCS) $(STD_SRCS)
	@$(MKDIR_P) $(dir $(SUETLIB_GEN_C))
	@echo "  TALLOW  src/compiler/suet/api.tlw"
	$(Q)$(TALLOW) render $(TALLOWC_FLAGS) --no-line --export-imports src/compiler/suet/api.tlw -o $(SUETLIB_GEN_C) \
		--public-header $(SUETLIB_GEN_API)
	$(Q)cmp -s $(SUETLIB_GEN_API) $(SUETLIB_API_H) || echo "  UPDATE  $(SUETLIB_API_H)"
	$(Q)cp $(SUETLIB_GEN_API) $(SUETLIB_API_H)

$(SUETLIB_API_H): $(SUETLIB_GEN_API)

# the VM's internals the tests reach (the -H header of suet/lib.tlw, the
# same modules the library links; its C is not compiled)
$(SUETLIB_GEN_H) $(SUETLIB_GEN_HC) &: $(TALLOW) $(SUET_TLW) $(TALLOWC_SRCS) $(STD_SRCS)
	@$(MKDIR_P) $(dir $(SUETLIB_GEN_H))
	@echo "  TALLOW  src/compiler/suet/lib.tlw"
	$(Q)$(TALLOW) render $(TALLOWC_FLAGS) --no-line --export-imports src/compiler/suet/lib.tlw -o $(SUETLIB_GEN_HC) -H $(SUETLIB_GEN_H)

$(OBJDIR)/libtallow-suet/tlwsuet.o: $(SUETLIB_GEN_C) src/libtallow-suet/tallow-suet-abi.h
	@$(MKDIR_P) $(dir $@)
	@echo "  CC      $<"
	$(Q)$(GEN_CC) -fPIC $(TALLOWC_DEFS) $(SUET_CFLAGS) -Isrc/libtallow-suet -c $< -o $@

$(SUETLIB_SHARED): $(SUETLIB_OBJS) $(RT_SHARED) src/libtallow-suet/libtallow-suet.map
	@echo "  LD      $@"
	$(Q)$(CC) -shared $(call ld_soname,$(SUETLIB_NAME)) $(call ld_exports,src/libtallow-suet/libtallow-suet.map) \
		$(LDFLAGS) -o $@ $(SUETLIB_OBJS) -L$(OUTDIR) -l$(RT_NAME) $(RPATH_ORIGIN) $(LDFLAGS_DEPS) $(SUET_LDFLAGS)
	$(Q)ln -sf $(call shlib,$(SUETLIB_NAME)) $(OUTDIR)/$(call shlib_soname,$(SUETLIB_NAME))

# the static archive (0.35.4), for a host that links every dependency
# statically: it links libtallow-rt-1.0.a itself (one runtime per process,
# here the static one) with --whole-archive and -rdynamic, so the VM's
# dlsym finds the runtime and the standard library's C
$(SUETLIB_STATIC): $(SUETLIB_OBJS)
	@echo "  AR      $@"
	$(Q)rm -f $@
	$(Q)$(AR) rcs $@ $(SUETLIB_OBJS)

$(SUETLIB_PC): Makefile config.mk rules.mk
	@$(MKDIR_P) $(dir $@)
	@echo "  GEN     $@"
	$(Q){ echo "prefix=$(PREFIX)"; \
	     echo "libdir=$(LIBDIR)"; \
	     echo "includedir=$(LIBINCLUDEDIR)"; \
	     echo ""; \
	     echo "Name: $(SUETLIB_NAME)"; \
	     echo "Description: libtallow-suet: run Tallow on the suet bytecode VM in process, sandboxed"; \
	     echo "Version: $(VERSION)"; \
	     echo "Requires: glib-2.0 gobject-2.0 $(RT_NAME)"; \
	     echo "Requires.private: $(SUET_PKGS)"; \
	     echo "Libs: -L\$${libdir} -l$(SUETLIB_NAME)"; \
	     echo "Cflags: -I\$${includedir}"; } > $@

# ---------------------------------------------------------------------------
# Self-hosted compiler: stage 1 is bootstrap/tallowc.c (checked-in C that
# an earlier tallow rendered of itself) compiled with gcc; stage 2 is
# tallowc built by stage 1 from src/compiler/; stage 3 is the C stage 2 renders
# of itself. The fixpoint check compares stage 2's and stage 3's C byte for
# byte. tallow0, the C stage-0 compiler, was retired at 0.11.0 (it lives
# in git history and the v0.10.x tags).
# ---------------------------------------------------------------------------

GEN_CC = $(CC) $(GEN_WARNINGS) $(CFLAGS_BUILD) -Isrc/runtime $(CFLAGS_DEPS)
# configuration the compiler reads through `inline c` (src/compiler/tallowc/main.tlw)
TALLOWC_DEFS_BASE = -DTLW_VERSION_STRING=\"$(VERSION)\" \
               -DTLW_STD_DIR=\"$(STDDIR)\" -DTLW_DEV_STD_DIR=\"$(CURDIR)/std\" \
               -DTLW_DEV_RT_DIR=\"$(CURDIR)/src/runtime\" -DTLW_DEV_OUT_DIR=\"$(CURDIR)/$(OUTDIR)\" \
               -DTLW_DEV_EXTRA=\"$(filter -fsanitize%,$(CFLAGS_BUILD))\" -DTLW_LUA_PKG=\"$(LUA_PKG)\" \
               -DTLW_GDB_DIR=\"$(GDBDIR)\" -DTLW_DEV_GDB_DIR=\"$(CURDIR)/src/gdb\"
# stage 1 only renders stage 2, so the commit it was built at may go stale
TALLOWC_DEFS = $(TALLOWC_DEFS_BASE) -DTLW_GIT_SHA=\"$(GIT_SHA)\"
# stage 2 (the installed tallow) reads the commit from a tiny object that
# is rewritten only when HEAD moves (0.32.3): a new commit or merge relinks
# tallow, so `tallow --version` names it, without recompiling the compiler.
# The commit is never in the generated C (only the macro's name is), so
# the stage2/stage3 fixpoint does not depend on it.
STAGE2_O     := $(OUTDIR)/stage2/tallowc.o
BUILD_INFO_C := $(OUTDIR)/stage2/build-info.c
BUILD_INFO_H := $(OUTDIR)/stage2/build-info.h
BUILD_INFO_O := $(OUTDIR)/stage2/build-info.o
STAGE2_DEFS  = $(TALLOWC_DEFS_BASE) -DTLW_GIT_SHA=tlw_build_git_sha -include $(BUILD_INFO_H)
GEN_LD = $(RT_STATIC) $(LDFLAGS) $(LDFLAGS_DEPS)
TALLOWC_FLAGS := -I src/compiler --std std

ifneq ($(TALLOWC_SRCS),)
compiler: $(TALLOW)
else
compiler:
	@true
endif

stage1: $(STAGE1)
stage2: $(STAGE2)

$(STAGE1_C): $(BOOTSTRAP_C)
	@$(MKDIR_P) $(dir $@)
	@echo "  BOOT    $<"
	$(Q)cp $< $@

$(STAGE1): $(STAGE1_C) $(RT_STATIC)
	@echo "  CC      $@"
	$(Q)$(GEN_CC) $(TALLOWC_DEFS) -o $@ $< $(GEN_LD)

$(STAGE2_C): $(STAGE1) $(TALLOWC_SRCS) $(STD_SRCS)
	@$(MKDIR_P) $(dir $@)
	@echo "  STAGE1  $(TALLOWC_MAIN)"
	$(Q)$(STAGE1) render $(TALLOWC_FLAGS) --no-line $(TALLOWC_MAIN) -o $@

$(BUILD_INFO_H):
	@$(MKDIR_P) $(dir $@)
	$(Q)printf '/* generated by rules.mk: the commit tallow was built at */\nextern const char tlw_build_git_sha[];\n' > $@

# rewritten only when the commit differs from the one it holds
$(BUILD_INFO_C): FORCE
	@$(MKDIR_P) $(dir $@)
	$(Q)line='const char tlw_build_git_sha[] = "$(GIT_SHA)";'; \
	if [ "$$(cat $@ 2>/dev/null)" != "$$line" ]; then printf '%s\n' "$$line" > $@; fi

$(BUILD_INFO_O): $(BUILD_INFO_C)
	@echo "  CC      $@"
	$(Q)$(GEN_CC) -c -o $@ $<

$(STAGE2_O): $(STAGE2_C) $(BUILD_INFO_H)
	@echo "  CC      $@"
	$(Q)$(GEN_CC) $(STAGE2_DEFS) -c -o $@ $<

$(STAGE2): $(STAGE2_O) $(BUILD_INFO_O) $(RT_STATIC)
	@echo "  LD      $@"
	$(Q)$(GEN_CC) -o $@ $(STAGE2_O) $(BUILD_INFO_O) $(GEN_LD)

FORCE:

$(STAGE3_C): $(STAGE2) $(TALLOWC_SRCS) $(STD_SRCS)
	@$(MKDIR_P) $(dir $@)
	@echo "  STAGE2  $(TALLOWC_MAIN)"
	$(Q)$(STAGE2) render $(TALLOWC_FLAGS) --no-line $(TALLOWC_MAIN) -o $@

$(TALLOW): $(STAGE2)
	$(Q)cp $< $@
	$(Q)ln -sf tallow $(OUTDIR)/tallowc

bootstrap-check: $(STAGE2_C) $(STAGE3_C)
	@echo "  FIXPT   stage2 vs stage3"
	$(Q)cmp $(STAGE2_C) $(STAGE3_C) && echo "  fixpoint reached: stage2 and stage3 C are byte-identical"

regen-bootstrap: $(STAGE3_C) bootstrap-check
	@$(MKDIR_P) bootstrap
	$(Q)cp $(STAGE3_C) bootstrap/tallowc.c
	@echo "  WROTE   bootstrap/tallowc.c"

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------

# suet's tests reach into the VM itself, so they link its objects statically
$(OBJDIR)/tests/libtallow-suet/%.o: CFLAGS += $(SUET_CFLAGS) -Isrc/libtallow-suet -I$(OUTDIR)/libtallow-suet
# (an explicit list: a pattern rule without a recipe would cancel the
# compile rule instead of adding the generated header as a prerequisite)
SUET_TEST_OBJS := $(patsubst %.c,$(OBJDIR)/%.o,$(wildcard tests/libtallow-suet/test-*.c))
$(SUET_TEST_OBJS): $(SUETLIB_GEN_H) $(SUETLIB_API_H)

$(OUTDIR)/tests/libtallow-suet/%: $(OBJDIR)/tests/libtallow-suet/%.o $(SUETLIB_OBJS) $(RT_STATIC) $(TEST_SUPPORT_OBJS)
	@$(MKDIR_P) $(dir $@)
	@echo "  LD      $@"
	$(Q)$(CC) $(LDFLAGS) -rdynamic -o $@ $< $(TEST_SUPPORT_OBJS) $(SUETLIB_OBJS) $(call ld_whole,$(RT_STATIC)) \
		$(LDFLAGS_DEPS) $(SUET_LDFLAGS)

$(OUTDIR)/tests/libtallow/%: $(OBJDIR)/tests/libtallow/%.o $(LIB_SHARED) $(TEST_SUPPORT_OBJS)
	@$(MKDIR_P) $(dir $@)
	@echo "  LD      $@"
	$(Q)$(CC) $(LDFLAGS) -rdynamic -o $@ $< $(TEST_SUPPORT_OBJS) -L$(OUTDIR) -l$(LIB_NAME) -l$(RT_NAME) \
		-Wl,-rpath,$(CURDIR)/$(OUTDIR) $(LDFLAGS_DEPS)

$(OUTDIR)/tests/%: $(OBJDIR)/tests/%.o $(RT_STATIC) $(TEST_SUPPORT_OBJS)
	@$(MKDIR_P) $(dir $@)
	@echo "  LD      $@"
	$(Q)$(CC) $(LDFLAGS) -o $@ $< $(TEST_SUPPORT_OBJS) $(RT_STATIC) $(LDFLAGS_DEPS)

$(OBJDIR)/tests/support/%.o: tests/support/%.c
	@$(MKDIR_P) $(dir $@)
	@echo "  CC      $<"
	$(Q)$(CC) $(CFLAGS) -Itests/support -DTLW_TEST_SRCDIR=\"$(CURDIR)\" \
		-DTLW_TEST_OUTDIR=\"$(CURDIR)/$(OUTDIR)\" -DTLW_TEST_SANITIZE=$(SANITIZE) \
		-c $< -o $@

GEN_CFLAGS_CORE := $(shell $(PKG_CONFIG) --cflags $(DEPS_CORE) 2>/dev/null)
TEST_ENV := TLW_TALLOW=$(CURDIR)/$(TALLOW) TLW_HAVE_GIREPO=$(HAVE_GIREPO) TLW_LUA_PKG='$(LUA_PKG)' TLW_HAVE_GMP=$(HAVE_GMP) \
            TLW_GEN_CFLAGS='$(GEN_WARNINGS) $(CFLAGS_BUILD) -Werror -I$(CURDIR)/src/runtime $(GEN_CFLAGS_CORE)' \
            TLW_GEN_LIBS='$(CURDIR)/$(RT_STATIC) $(LDFLAGS) $(LDFLAGS_DEPS)' \
            TALLOW_GIR_PATH=../../fixtures/gir G_DEBUG=gc-friendly ASAN_OPTIONS=detect_leaks=1 \
            LSAN_OPTIONS=suppressions=$(CURDIR)/tests/lsan.supp:print_suppressions=0

# with GObject Introspection available, the suite also builds the GIRs
# (test-libtallow embeds the compiler from Tallow through Tallow-1.0.gir);
# not under SANITIZE=1, where g-ir-scanner cannot run the ASan-built
# libraries to introspect them (the test then skips)
ifeq ($(HAVE_GIR)$(SANITIZE),10)
TESTS_GIR := gir
endif

tests: all $(TEST_BINS) $(TESTS_GIR)
	@echo "  TEST    shellcheck"
	$(Q)shellcheck tests/support/*.sh
	$(Q)set -e; for t in $(TEST_BINS); do \
		echo "  TEST    $$t"; \
		$(TEST_ENV) $$t; \
	done
	$(Q)bash tests/support/check-build.sh $(OUTDIR) $(DEBUG) $(SANITIZE) $(HAVE_FFI) '$(filter -fsanitize%,$(CFLAGS_BUILD))' $(TALLOW)
	$(Q)bash tests/support/check-diagnostics.sh
	$(Q)bash tests/support/check-lowering.sh
	$(Q)bash tests/support/org-snippets.sh $(TALLOW)
	$(Q)if [ -x $(TALLOW) ]; then bash tests/support/check-fmt.sh $(TALLOW); fi
	$(Q)bash tests/support/check-examples.sh $(TALLOW) $(OUTDIR) '$(LUA_PKG)' '$(filter -fsanitize%,$(CFLAGS_BUILD))'
	$(Q)if [ "$(HAVE_FFI)" = "1" ]; then bash tests/support/check-suet.sh $(TALLOW) $(OUTDIR); fi
	$(Q)bash tests/support/check-skill.sh
	$(Q)$(MAKE) --no-print-directory test-emacs
	$(Q)$(MAKE) --no-print-directory test-self
	$(Q)$(MAKE) --no-print-directory fuzz-self
	$(Q)if [ -n "$(TALLOWC_SRCS)" ]; then $(MAKE) --no-print-directory bootstrap-check; fi
	@echo "  all tests passed"

test: tests

# The Emacs integration (editors/emacs: tallow-mode and ob-tallow) under
# ERT in batch Emacs, against the tallow just built (and its std/); run by
# `make tests`, and skipped with a message when $(EMACS) is not installed.
EMACS_TEST_FILES := editors/emacs/test/tallow-mode-test.el editors/emacs/test/ob-tallow-test.el

test-emacs: all
	@if command -v $(EMACS) > /dev/null 2>&1; then \
		echo "  ERT     $(EMACS_TEST_FILES)"; \
		TALLOW_PROGRAM=$(CURDIR)/$(TALLOW) $(EMACS) -Q --batch -L editors/emacs -l ert \
		    $(addprefix -l ,$(EMACS_TEST_FILES)) -f ert-run-tests-batch-and-exit; \
	else \
		echo "  SKIP    test-emacs: '$(EMACS)' not found (EMACS=... names another)"; \
	fi

# The test blocks of the property files under tests/fuzz/ (regressions of
# the compiler's own pure core: JSON, YAML, positions, ...), against the
# compiler's sources; `make fuzz-self` fuzzes their properties.
SELF_TEST_SRCS := $(wildcard tests/fuzz/*.tlw)

test-self: all
	@echo "  TEST    tests/fuzz (tallow test)"
	$(Q)set -e; for f in $(SELF_TEST_SRCS); do \
		$(TEST_ENV) XDG_CACHE_HOME=$(CURDIR)/$(OUTDIR)/cache $(TALLOW) test -I src/compiler --std std $$f > $(OUTDIR)/test-self.log 2>&1 \
			|| { cat $(OUTDIR)/test-self.log; exit 1; }; \
	done

tests-sanitize:
	$(MAKE) DEBUG=1 SANITIZE=1 tests

test-valgrind: all $(TEST_BINS)
	$(Q)for t in $(TEST_BINS); do \
		$(TEST_ENV) TLW_TEST_VALGRIND=1 valgrind --error-exitcode=1 --leak-check=full -q $$t || exit 1; \
	done

fuzz: $(TALLOW)
	$(Q)bash tests/support/fuzz.sh $(TALLOW)

# tallow fuzz over tallow's own contracts (the pure core of src/compiler/
# and std/, and the properties in tests/fuzz/): a fixed seed, roots in
# parallel; FUZZ_SELF_SEED=random for a fresh one, FUZZ_SELF_RUNS for more
FUZZ_SELF_SEED ?= 20261114
FUZZ_SELF_RUNS ?= 200
FUZZ_SELF_JOBS ?= 4

fuzz-self: all
	$(Q)XDG_CACHE_HOME=$(CURDIR)/$(OUTDIR)/cache bash tests/support/fuzz-self.sh $(TALLOW) $(OUTDIR)/fuzz-self \
		$(FUZZ_SELF_SEED) $(FUZZ_SELF_RUNS) $(FUZZ_SELF_JOBS)

# tallow verify on the contracts inside its fragment (integers and
# booleans); needs z3 or cvc5. Reports in $(OUTDIR)/verify-self/.
verify-self: all
	$(Q)bash tests/support/verify-self.sh $(TALLOW) $(OUTDIR)/verify-self

coverage:
	$(MAKE) clean
	$(MAKE) CFLAGS_BUILD="-O0 -g --coverage" LDFLAGS="--coverage" tests
	$(Q)lcov --capture --directory $(OBJDIR) --output-file $(OUTDIR)/coverage.info
	$(Q)lcov --summary $(OUTDIR)/coverage.info

# every program under examples/: built, and run against expected.out
examples: all
	$(Q)bash tests/support/check-examples.sh $(TALLOW) $(OUTDIR) '$(LUA_PKG)' '$(filter -fsanitize%,$(CFLAGS_BUILD))'

test-gtk: all $(OUTDIR)/tests/test-corpus
	$(Q)TLW_TEST_GTK=1 $(TEST_ENV) $(OUTDIR)/tests/test-corpus -p /corpus/tallow/gir/gtk_window -p /corpus/tallow/gir/gtk_counter

# ---------------------------------------------------------------------------
# GIR for the runtime and libtallow (make GIR=1 gir)
# ---------------------------------------------------------------------------

gir: $(RT_SHARED) $(LIB_SHARED) $(if $(SUET_TARGETS),$(SUETLIB_SHARED))
	@echo "  GIR     TallowRt-$(API_VERSION).gir"
	$(Q)LD_LIBRARY_PATH=$(CURDIR)/$(OUTDIR) $(GIR_SCANNER) --warn-all --warn-error --namespace=TallowRt --nsversion=$(API_VERSION) \
		--identifier-prefix=Tlw --symbol-prefix=tlw --include=GLib-2.0 --include=GObject-2.0 \
		--include=Gio-2.0 --library=$(RT_NAME) --library-path=$(OUTDIR) \
		-DTALLOW_RT_COMPILATION -Isrc/runtime $(CFLAGS_DEPS) \
		--output=$(OUTDIR)/TallowRt-$(API_VERSION).gir $(RT_GIR_HDRS) $(RT_GIR_SRCS) >/dev/null
	$(Q)$(GIR_COMPILER) --output=$(OUTDIR)/TallowRt-$(API_VERSION).typelib $(OUTDIR)/TallowRt-$(API_VERSION).gir
	@echo "  GIR     Tallow-$(API_VERSION).gir"
	$(Q)LD_LIBRARY_PATH=$(CURDIR)/$(OUTDIR) $(GIR_SCANNER) --warn-all --warn-error --namespace=Tallow --nsversion=$(API_VERSION) \
		--identifier-prefix=Tallow --symbol-prefix=tallow --include=GObject-2.0 \
		--library=$(LIB_NAME) --library-path=$(OUTDIR) --c-include=tallow.h --pkg-export=$(LIB_NAME) \
		-DTALLOW_COMPILATION -Isrc/libtallow -Isrc/runtime $(CFLAGS_DEPS) \
		--output=$(OUTDIR)/Tallow-$(API_VERSION).gir src/libtallow/tallow.h $(LIB_API_H) >/dev/null
	$(Q)$(GIR_COMPILER) --output=$(OUTDIR)/Tallow-$(API_VERSION).typelib $(OUTDIR)/Tallow-$(API_VERSION).gir
ifneq ($(SUET_TARGETS),)
	@echo "  GIR     TallowSuet-$(API_VERSION).gir"
	$(Q)LD_LIBRARY_PATH=$(CURDIR)/$(OUTDIR) $(GIR_SCANNER) --warn-all --warn-error --namespace=TallowSuet --nsversion=$(API_VERSION) \
		--identifier-prefix=Tallow --symbol-prefix=tallow --include=GObject-2.0 \
		--library=$(SUETLIB_NAME) --library-path=$(OUTDIR) --c-include=tallow-suet.h --pkg-export=$(SUETLIB_NAME) \
		-Isrc/libtallow-suet -Isrc/runtime $(CFLAGS_DEPS) \
		--output=$(OUTDIR)/TallowSuet-$(API_VERSION).gir $(SUETLIB_HDRS) >/dev/null
	$(Q)$(GIR_COMPILER) --output=$(OUTDIR)/TallowSuet-$(API_VERSION).typelib $(OUTDIR)/TallowSuet-$(API_VERSION).gir
endif

# ---------------------------------------------------------------------------
# Install
# ---------------------------------------------------------------------------

install: all
	$(INSTALL) -d $(DESTDIR)$(BINDIR) $(DESTDIR)$(LIBDIR) $(DESTDIR)$(PKGCONFIGDIR) \
		$(DESTDIR)$(RTINCLUDEDIR) $(DESTDIR)$(STDDIR)/tallow
	if [ -f $(TALLOW) ]; then $(INSTALL) -m 755 $(TALLOW) $(DESTDIR)$(BINDIR)/tallow; \
		ln -sf tallow $(DESTDIR)$(BINDIR)/tallowc; \
		ln -sf tallow $(DESTDIR)$(BINDIR)/tallow-lsp; \
		ln -sf tallow $(DESTDIR)$(BINDIR)/tallow-dap; fi
	$(INSTALL) -d $(DESTDIR)$(GDBDIR)
	$(INSTALL) -m 644 src/gdb/tallow_gdb.py $(DESTDIR)$(GDBDIR)/
	$(INSTALL) -m 644 $(RT_STATIC) $(DESTDIR)$(LIBDIR)/
	$(INSTALL) -m 755 $(RT_SHARED) $(DESTDIR)$(LIBDIR)/$(call shlib_soname,$(RT_NAME))
	ln -sf $(call shlib_soname,$(RT_NAME)) $(DESTDIR)$(LIBDIR)/$(call shlib,$(RT_NAME))
	$(INSTALL) -m 644 $(RT_PC) $(DESTDIR)$(PKGCONFIGDIR)/
	$(INSTALL) -m 644 $(RT_HDRS) $(DESTDIR)$(RTINCLUDEDIR)/
	$(INSTALL) -m 644 $(STD_SRCS) $(DESTDIR)$(STDDIR)/tallow/
	$(INSTALL) -d $(DESTDIR)$(STDDIR)/tallow/extras/tui
	$(INSTALL) -m 644 $(EXTRAS_TUI_SRCS) $(DESTDIR)$(STDDIR)/tallow/extras/tui/
	$(INSTALL) -d $(DESTDIR)$(LIBINCLUDEDIR)
	$(INSTALL) -m 755 $(LIB_SHARED) $(DESTDIR)$(LIBDIR)/$(call shlib_soname,$(LIB_NAME))
	ln -sf $(call shlib_soname,$(LIB_NAME)) $(DESTDIR)$(LIBDIR)/$(call shlib,$(LIB_NAME))
	$(INSTALL) -m 644 $(LIB_PC) $(DESTDIR)$(PKGCONFIGDIR)/
	$(INSTALL) -m 644 $(LIB_HDRS) $(DESTDIR)$(LIBINCLUDEDIR)/
	$(CC) $(LDFLAGS) -o $(DESTDIR)$(BINDIR)/tallow-watch $(WATCH_OBJS) -L$(OUTDIR) -l$(LIB_NAME) -l$(RT_NAME) $(LDFLAGS_DEPS)
	# the GIRs and typelibs, when `make GIR=1 gir` built them
	if [ -f $(OUTDIR)/Tallow-$(API_VERSION).typelib ]; then $(INSTALL) -d $(DESTDIR)$(GIRDIR) $(DESTDIR)$(TYPELIBDIR); \
		$(INSTALL) -m 644 $(wildcard $(OUTDIR)/*-$(API_VERSION).gir) $(DESTDIR)$(GIRDIR)/; \
		$(INSTALL) -m 644 $(wildcard $(OUTDIR)/*-$(API_VERSION).typelib) $(DESTDIR)$(TYPELIBDIR)/; fi
	if [ -f $(SUET) ]; then $(INSTALL) -m 755 $(SUET) $(DESTDIR)$(BINDIR)/tallow-suet; \
		$(INSTALL) -m 755 $(SUETLIB_SHARED) $(DESTDIR)$(LIBDIR)/$(call shlib_soname,$(SUETLIB_NAME)); \
		$(INSTALL) -m 644 $(SUETLIB_STATIC) $(DESTDIR)$(LIBDIR)/; \
		ln -sf $(call shlib_soname,$(SUETLIB_NAME)) $(DESTDIR)$(LIBDIR)/$(call shlib,$(SUETLIB_NAME)); \
		$(INSTALL) -m 644 $(SUETLIB_PC) $(DESTDIR)$(PKGCONFIGDIR)/; \
		$(INSTALL) -m 644 $(SUETLIB_HDRS) $(DESTDIR)$(LIBINCLUDEDIR)/; fi
	$(INSTALL) -d $(DESTDIR)$(LISPDIR)
	$(INSTALL) -m 644 editors/emacs/tallow-mode.el editors/emacs/ob-tallow.el $(DESTDIR)$(LISPDIR)/

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/tallow0 $(DESTDIR)$(BINDIR)/tallow $(DESTDIR)$(BINDIR)/tallowc $(DESTDIR)$(BINDIR)/tallow-lsp \
		$(DESTDIR)$(BINDIR)/tallow-dap \
		$(DESTDIR)$(BINDIR)/tallow-watch
	rm -rf $(DESTDIR)$(GDBDIR)
	rm -f $(DESTDIR)$(LIBDIR)/lib$(RT_NAME).* $(DESTDIR)$(PKGCONFIGDIR)/$(RT_NAME).pc
	rm -rf $(DESTDIR)$(RTINCLUDEDIR) $(DESTDIR)$(STDDIR)
	rm -f $(DESTDIR)$(LIBDIR)/lib$(LIB_NAME).* $(DESTDIR)$(PKGCONFIGDIR)/$(LIB_NAME).pc
	rm -f $(DESTDIR)$(BINDIR)/tallow-suet $(DESTDIR)$(LIBDIR)/lib$(SUETLIB_NAME).* $(DESTDIR)$(PKGCONFIGDIR)/$(SUETLIB_NAME).pc
	rm -rf $(DESTDIR)$(LIBINCLUDEDIR)
	rm -f $(DESTDIR)$(LISPDIR)/tallow-mode.el $(DESTDIR)$(LISPDIR)/ob-tallow.el
	rm -f $(DESTDIR)$(GIRDIR)/TallowRt-$(API_VERSION).gir $(DESTDIR)$(GIRDIR)/Tallow-$(API_VERSION).gir \
		$(DESTDIR)$(GIRDIR)/TallowSuet-$(API_VERSION).gir $(DESTDIR)$(TYPELIBDIR)/TallowRt-$(API_VERSION).typelib \
		$(DESTDIR)$(TYPELIBDIR)/Tallow-$(API_VERSION).typelib $(DESTDIR)$(TYPELIBDIR)/TallowSuet-$(API_VERSION).typelib

# ---------------------------------------------------------------------------
# Agent skill
#
# Mirrors agent-skills/scripts/install.sh: the bundle is copied (or, with
# SKILLS_LINK=1, symlinked from this tree) into $(AGENTS_HOME)/skills and
# then symlinked from each agent's skills directory. A target that exists
# but is not this skill is left alone and reported.
# ---------------------------------------------------------------------------

SKILL_NAME := tallow
SKILL_SRC  := $(CURDIR)/skills/$(SKILL_NAME)
SKILL_DST  := $(AGENTS_HOME)/skills/$(SKILL_NAME)
SKILL_LINKS := $(CLAUDE_DIR)/skills/$(SKILL_NAME) $(GROK_DIR)/skills/$(SKILL_NAME)

install-skills:
	@test -f "$(SKILL_SRC)/SKILL.md" || { echo "missing $(SKILL_SRC)/SKILL.md"; exit 1; }
	@$(MKDIR_P) "$(AGENTS_HOME)/skills"
	@dst="$(SKILL_DST)"; \
	if [ -L "$$dst" ]; then rm -f "$$dst" || exit 1; \
	elif [ -e "$$dst" ]; then \
		grep -qx "name: $(SKILL_NAME)" "$$dst/SKILL.md" 2>/dev/null || \
			{ echo "$$dst exists and is not the $(SKILL_NAME) skill; leaving it"; exit 1; }; \
		rm -rf "$$dst" || exit 1; \
	fi; \
	if [ "$(SKILLS_LINK)" = "1" ]; then ln -s "$(SKILL_SRC)" "$$dst" || exit 1; \
	else cp -R "$(SKILL_SRC)" "$$dst" && chmod -R u+rwX,go+rX "$$dst" || exit 1; fi; \
	echo "  INSTALL $$dst"
	@for link in $(SKILL_LINKS); do \
		$(MKDIR_P) "$$(dirname "$$link")"; \
		if [ -L "$$link" ]; then rm -f "$$link"; \
		elif [ -e "$$link" ]; then \
			grep -qx "name: $(SKILL_NAME)" "$$link/SKILL.md" 2>/dev/null || \
				{ echo "$$link exists and is not the $(SKILL_NAME) skill; leaving it"; exit 1; }; \
			rm -rf "$$link" || exit 1; \
		fi; \
		ln -s "$(SKILL_DST)" "$$link" && echo "  LINK    $$link -> $(SKILL_DST)" || exit 1; \
	done

uninstall-skills:
	@for p in $(SKILL_LINKS) $(SKILL_DST); do \
		if [ -L "$$p" ]; then rm -f "$$p" && echo "  REMOVE  $$p"; \
		elif [ -e "$$p" ] && grep -qx "name: $(SKILL_NAME)" "$$p/SKILL.md" 2>/dev/null; then \
			rm -rf "$$p" && echo "  REMOVE  $$p"; fi; \
	done

# ---------------------------------------------------------------------------
# Housekeeping
# ---------------------------------------------------------------------------

clean:
	rm -rf build

distclean: clean

check-deps:
	@for d in $(DEPS_CORE); do \
		if $(PKG_CONFIG) --exists $$d; then echo "  ok      $$d"; else echo "  MISSING $$d"; fi; \
	done
	@echo "  libdex:  $(if $(filter 1,$(HAVE_DEX)),yes,no (async disabled))"
	@echo "  lua:     $(LUA_FLAVOUR)"

list-packages:
	@echo "core:      $(PKGS_CORE)"
	@echo "gir:       $(PKGS_GIR)"
	@echo "async:     $(PKGS_ASYNC)"
	@echo "lsp:       (none: the JSON reader is part of tallow)"
	@echo "lua:       $(PKGS_LUA)"
	@echo "embed:     $(PKGS_EMBED) (libtallow's in-process backend; gcc is the fallback)"
	@echo "num:       $(PKGS_NUM) (tallow.num: BigInt, Rational, BigFloat)"
	@echo "suet:      $(PKGS_SUET) (tallow-suet, libtallow-suet; GIR calls need the second)"
	@echo "extra:     $(PKGS_EXTRA)"
	@echo "verify:    $(PKGS_VERIFY) (or cvc5: tallow verify and the verify/ corpus, skipped without one)"
	@echo "debug:     $(PKGS_DEBUG) (tallow dap, the pretty-printers and their tests, skipped without it)"
	@echo "emacs:     $(PKGS_EMACS) (make test-emacs: tallow-mode and ob-tallow under ERT, skipped without it)"
	@echo "tooling:   $(PKGS_TOOLING)"

show-config:
	@echo "tallow $(VERSION) ($(GIT_SHA))"
	@echo "build:     $(BUILD_TYPE)  out: $(OUTDIR)"
	@echo "prefix:    $(PREFIX)"
	@echo "lua:       $(LUA_FLAVOUR)  dex: $(HAVE_DEX)  gccjit: $(HAVE_GCCJIT)  gmp: $(HAVE_GMP)"
	@echo "suet:      ffi: $(HAVE_FFI)  girepository: $(HAVE_GIREPO)"
	@echo "CFLAGS:    $(CFLAGS)"

help:
	@echo "tallow $(VERSION) - TALLOW: Tallow Ain't Like Lame Obsolete Wrappers"
	@echo ""
	@echo "  all              runtime and tallow, bootstrapped from bootstrap/tallowc.c (default)"
	@echo "  runtime          libtallow-rt (static, shared, pkg-config)"
	@echo "  libtallow        the compiler as a GObject library (libtallow-1.0, GCCJIT=auto|1|0) and tallow-watch"
	@echo "  suet             the bytecode VM: tallow-suet and libtallow-suet-1.0 (needs libffi)"
	@echo "  stage1 stage2    individual bootstrap stages"
	@echo "  tests            hermetic test suite (unit, corpus, diagnostics, skill)"
	@echo "  tests-sanitize   tests under ASan/UBSan (DEBUG=1 SANITIZE=1)"
	@echo "  bootstrap-check  stage2 and stage3 C must be byte-identical"
	@echo "  regen-bootstrap  write bootstrap/tallowc.c from a verified stage3"
	@echo "  gir              TallowRt, Tallow and TallowSuet GIR + typelibs (GIR=1)"
	@echo "  fuzz             long AFL++ run against tallow (opt-in)"
	@echo "  coverage         gcov/lcov line coverage report (opt-in)"
	@echo "  test-valgrind    tests under valgrind (opt-in)"
	@echo "  examples         build every example; run the headless ones against expected.out"
	@echo "  test-gtk         only the GTK corpus cases (render + compile; needs gtk4-devel)"
	@echo "  test-emacs       ERT tests of tallow-mode and ob-tallow (EMACS=$(EMACS); skips without it)"
	@echo "  install          binaries, runtime, libtallow, headers, std library, Emacs modes"
	@echo "  install-skills   install the /tallow agent skill (SKILLS_LINK=1 to symlink)"
	@echo "  list-packages    Fedora build packages"
	@echo "  check-deps       report which optional dependencies were found"
	@echo "  show-config      print the build configuration"
	@echo "  clean            remove build/"
	@echo ""
	@echo "Examples:"
	@echo "  make -j8 && make tests"
	@echo "  make DEBUG=1 SANITIZE=1 tests"
	@echo "  make bootstrap-check"
	@echo "  make install PREFIX=\$$HOME/.local"
