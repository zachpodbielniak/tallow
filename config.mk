# SPDX-License-Identifier: AGPL-3.0-or-later
#
# config.mk - feature, dependency and flag selection for tallow.
#
# TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
#
# This file only decides *what* gets built and *how* it is compiled. The
# reusable recipes live in rules.mk and the target/source orchestration in
# the Makefile. Override anything on the command line:
#   make DEBUG=1
#   make DEBUG=1 SANITIZE=1 tests
#   make PREFIX=/usr install

PROJECT_NAME  := tallow
VERSION_MAJOR := 0
VERSION_MINOR := 48
VERSION_MICRO := 0
VERSION       := $(VERSION_MAJOR).$(VERSION_MINOR).$(VERSION_MICRO)
API_VERSION   := 1.0
RT_NAME       := tallow-rt-$(API_VERSION)

GIT_SHA := $(shell git rev-parse --short HEAD 2>/dev/null || echo unknown)

# ---------------------------------------------------------------------------
# Install layout
# ---------------------------------------------------------------------------

PREFIX        ?= /usr/local
BINDIR        ?= $(PREFIX)/bin
LIBDIR_SUFFIX := $(shell if [ -d /usr/lib64 ]; then echo lib64; else echo lib; fi)
LIBDIR        ?= $(PREFIX)/$(LIBDIR_SUFFIX)
INCLUDEDIR    ?= $(PREFIX)/include
DATADIR       ?= $(PREFIX)/share
PKGCONFIGDIR  ?= $(LIBDIR)/pkgconfig
GIRDIR        ?= $(DATADIR)/gir-1.0
TYPELIBDIR    ?= $(LIBDIR)/girepository-1.0
STDDIR        ?= $(DATADIR)/tallow/std
# the gdb pretty-printers (0.19), for `source` and tallow dap
GDBDIR        ?= $(DATADIR)/tallow/gdb
LISPDIR       ?= $(DATADIR)/emacs/site-lisp
RTINCLUDEDIR  ?= $(INCLUDEDIR)/tallow-rt-$(API_VERSION)
LIBINCLUDEDIR ?= $(INCLUDEDIR)/tallow-$(API_VERSION)

# ---------------------------------------------------------------------------
# Build type
# ---------------------------------------------------------------------------

DEBUG    ?= 0
SANITIZE ?= 0
GIR      ?= 0
V        ?= 0
# inline lua flavour: puc (Lua 5.4) or jit (LuaJIT); auto picks puc when
# its pkg-config module exists, else jit, else none (inline lua disabled)
LUA      ?= auto
# libtallow's loading backend: auto uses libgccjit when its header is
# found (in-process compile), else only the gcc-subprocess backend is built
GCCJIT   ?= auto

ifeq ($(DEBUG),1)
    BUILD_TYPE := debug
else
    BUILD_TYPE := release
endif

ifeq ($(V),1)
    Q :=
else
    Q := @
endif

# Sanitized builds get their own tree: make does not notice a change of
# compiler flags, so sharing one would silently mix plain and
# instrumented objects.
# macOS builds with Apple's clang (what `gcc` is there) and Homebrew's
# libraries. DARWIN comes from uname and is never passed.
DARWIN := $(if $(filter Darwin,$(shell uname -s)),1,0)

OUTDIR := build/$(BUILD_TYPE)$(if $(filter 1,$(SANITIZE)),-sanitize)
OBJDIR := $(OUTDIR)/obj

CC           := gcc
AR           := ar
PKG_CONFIG   ?= pkg-config
GIR_SCANNER  ?= g-ir-scanner
GIR_COMPILER ?= g-ir-compiler
INSTALL      := install
MKDIR_P      := mkdir -p

# ---------------------------------------------------------------------------
# System dependencies (pkg-config names)
#
# Fedora packages (always): gcc make pkgconf-pkg-config glib2-devel ShellCheck
# Fedora packages (features): gobject-introspection-devel libdex-devel
#   lua-devel lua-lgi luajit-devel libffi-devel gtk4-devel gmp-devel mpfr-devel
# Fedora packages (opt-in tooling): lcov american-fuzzy-lop valgrind
# Fedora packages (tallow verify, and the verify/ corpus): z3 (or cvc5)
# `make list-packages` prints the full list.
# ---------------------------------------------------------------------------

DEPS_CORE := glib-2.0 gobject-2.0 gio-2.0 gio-unix-2.0 gmodule-2.0
DEPS_DEX  := libdex-1

define check_dep
$(if $(shell $(PKG_CONFIG) --exists $(1) && echo yes),,$(error Missing pkg-config module '$(1)'; run `make list-packages` for the Fedora package))
endef

SKIP_DEP_CHECK_GOALS := clean distclean install-skills uninstall-skills help \
                        list-packages show-config
ifneq ($(filter-out $(SKIP_DEP_CHECK_GOALS),$(or $(MAKECMDGOALS),all)),)
    $(foreach dep,$(DEPS_CORE),$(call check_dep,$(dep)))
endif

HAVE_DEX  := $(shell $(PKG_CONFIG) --exists $(DEPS_DEX) && echo 1 || echo 0)
# suet, the bytecode VM (tallow 0.22): libffi for every foreign call, and
# libgirepository (girepository-2.0, part of GLib >= 2.80) for GIR calls
HAVE_FFI  := $(shell $(PKG_CONFIG) --exists libffi && echo 1 || echo 0)
HAVE_GIREPO := $(shell $(PKG_CONFIG) --exists girepository-2.0 && echo 1 || echo 0)
HAVE_GIR  := $(shell $(PKG_CONFIG) --exists gobject-introspection-1.0 && echo 1 || echo 0)
# tallow.num (BigInt, Rational, BigFloat): the runtime carries them when
# both GMP and MPFR are found (tallow 0.15)
DEPS_NUM  := gmp mpfr
HAVE_GMP  := $(shell $(PKG_CONFIG) --exists $(DEPS_NUM) && echo 1 || echo 0)

ifeq ($(LUA),auto)
    LUA_FLAVOUR := $(shell if $(PKG_CONFIG) --exists lua5.4 || $(PKG_CONFIG) --exists lua; then echo puc; elif $(PKG_CONFIG) --exists luajit; then echo jit; else echo none; fi)
else
    LUA_FLAVOUR := $(LUA)
endif
ifeq ($(LUA_FLAVOUR),puc)
    LUA_PKG := $(shell if $(PKG_CONFIG) --exists lua5.4; then echo lua5.4; else echo lua; fi)
else ifeq ($(LUA_FLAVOUR),jit)
    LUA_PKG := luajit
else
    LUA_PKG :=
endif

ifeq ($(GCCJIT),auto)
    HAVE_GCCJIT := $(shell test -f /usr/include/libgccjit.h && echo 1 || echo 0)
else ifeq ($(GCCJIT),1)
    HAVE_GCCJIT := 1
else
    HAVE_GCCJIT := 0
endif
ifeq ($(HAVE_GCCJIT),1)
    CFLAGS_GCCJIT  := -DTALLOW_HAVE_GCCJIT=1
    LDFLAGS_GCCJIT := -lgccjit
endif

CFLAGS_DEPS  := $(shell $(PKG_CONFIG) --cflags $(DEPS_CORE) 2>/dev/null)
LDFLAGS_DEPS := $(shell $(PKG_CONFIG) --libs $(DEPS_CORE) 2>/dev/null) -lm

ifeq ($(HAVE_DEX),1)
    CFLAGS_DEPS  += $(shell $(PKG_CONFIG) --cflags $(DEPS_DEX)) -DTLW_HAVE_DEX=1
    LDFLAGS_DEPS += $(shell $(PKG_CONFIG) --libs $(DEPS_DEX))
endif
ifeq ($(HAVE_GMP),1)
    CFLAGS_DEPS  += $(shell $(PKG_CONFIG) --cflags $(DEPS_NUM)) -DTLW_HAVE_GMP=1
    LDFLAGS_DEPS += $(shell $(PKG_CONFIG) --libs $(DEPS_NUM))
endif
ifneq ($(LUA_PKG),)
    CFLAGS_LUA  := $(shell $(PKG_CONFIG) --cflags $(LUA_PKG)) -DTLW_HAVE_LUA=1 -DTLW_LUA_FLAVOUR=\"$(LUA_FLAVOUR)\"
    LDFLAGS_LUA := $(shell $(PKG_CONFIG) --libs $(LUA_PKG))
    CFLAGS_DEPS  += $(CFLAGS_LUA)
    LDFLAGS_DEPS += $(LDFLAGS_LUA)
endif

# ---------------------------------------------------------------------------
# Compiler flags
# ---------------------------------------------------------------------------

# gcc's -Wcast-function-type accepts a destroy function cast to
# GDestroyNotify; clang gives the name to a stricter warning that refuses it
# and calls gcc's meaning -Wcast-function-type-mismatch
WARN_CAST_FN := $(if $(filter 1,$(DARWIN)),-Wcast-function-type-mismatch,-Wcast-function-type)

WARNINGS := -Wall -Wextra -Wshadow -Wformat=2 -Wpointer-arith \
            -Wmissing-prototypes -Wstrict-prototypes -Wdeclaration-after-statement \
            -Wundef -Wwrite-strings $(WARN_CAST_FN) -Wunused-parameter

# The flags every piece of *generated* C must compile cleanly under; the
# test suite adds -Werror so a warning in generated code fails the run.
GEN_WARNINGS := -std=gnu89 -Wall -Wextra $(WARN_CAST_FN) -Wunused-parameter \
                -Wshadow -Wformat=2 -Wdeclaration-after-statement

# what clang reports and gcc accepts in the same C: `if ((a == b))`, a
# `static inline` helper nobody calls, a cast in front of a call whose
# result is dropped, `~0 << n`, bytes that are not UTF-8 in a string, and
# GTK's headers repeating a typedef. gcc still holds the C to all the rest
ifeq ($(DARWIN),1)
    GEN_WARNINGS += -Wno-parentheses-equality -Wno-unused-function -Wno-unused-value \
                    -Wno-shift-negative-value -Wno-invalid-source-encoding -Wno-typedef-redefinition
endif

CFLAGS_BASE := -std=gnu89 $(WARNINGS) -fPIC -MMD -MP \
               -DTLW_VERSION_STRING=\"$(VERSION)\" \
               -DTLW_GIT_SHA=\"$(GIT_SHA)\" \
               -DTLW_STD_DIR=\"$(STDDIR)\" \
               -DTLW_DEV_STD_DIR=\"$(CURDIR)/std\" \
               -DTLW_DEV_RT_DIR=\"$(CURDIR)/src/runtime\" \
               -DTLW_DEV_OUT_DIR=\"$(CURDIR)/$(OUTDIR)\" \
               -DTLW_RT_INCLUDE_DIR=\"$(RTINCLUDEDIR)\" \
               -DTLW_LIB_DIR=\"$(LIBDIR)\"

ifeq ($(DEBUG),1)
    CFLAGS_BUILD := -g -O0
else
    CFLAGS_BUILD := -O2 -g
endif

ifeq ($(SANITIZE),1)
    CFLAGS_BUILD += -fsanitize=address,undefined -fno-omit-frame-pointer
    LDFLAGS_SAN  := -fsanitize=address,undefined
endif

CFLAGS_INC := -Isrc/runtime -I$(OUTDIR)/include

CFLAGS  := $(CFLAGS_BASE) $(CFLAGS_BUILD) $(CFLAGS_INC) $(CFLAGS_DEPS)
LDFLAGS := $(LDFLAGS_SAN)

# ---------------------------------------------------------------------------
# Shared libraries: ELF, or Mach-O on macOS
#
#   $(call shlib,NAME)          the file name (libNAME.so)
#   $(call shlib_soname,NAME)   the name programs record (libNAME.so.0)
#   $(call ld_soname,NAME)      the flag that records it
#   $(call ld_exports,MAP)      export only what a version script lists
#   $(call ld_whole,ARCHIVE)    link every object of an archive
#   $(LD_ORIGIN)                the directory of the loading library, for a recipe
# ---------------------------------------------------------------------------

ifeq ($(DARWIN),1)
    SHLIB_EXT    := dylib
    shlib_soname  = lib$(1).0.dylib
    ld_soname     = -Wl,-install_name,@rpath/$(call shlib_soname,$(1))
    # ld64 has no version scripts: the same map, read as a list of symbols
    ld_exports    = $$(sed -n '/global:/,/local:/s/^[[:space:]]*\([a-z_*]*\);$$/-Wl,-exported_symbol,_\1/p' $(1))
    ld_whole      = -Wl,-force_load,$(1)
    LD_ORIGIN    := @loader_path
else
    SHLIB_EXT    := so
    shlib_soname  = lib$(1).so.0
    ld_soname     = -Wl,-soname,$(call shlib_soname,$(1))
    ld_exports    = -Wl,--version-script=$(1)
    ld_whole      = -Wl,--whole-archive $(1) -Wl,--no-whole-archive
    LD_ORIGIN    := '$$ORIGIN'
endif
shlib = lib$(1).$(SHLIB_EXT)

# ---------------------------------------------------------------------------
# Agent skill install locations (mirrors agent-skills/scripts/install.sh)
# ---------------------------------------------------------------------------

AGENTS_HOME ?= $(HOME)/.agents
CLAUDE_DIR  ?= $(HOME)/.claude
GROK_DIR    ?= $(HOME)/.grok
SKILLS_LINK ?= 0

# the Emacs that runs `make test-emacs` (editors/emacs under ERT)
EMACS       ?= emacs

# ---------------------------------------------------------------------------
# Fedora packages, by feature (printed by `make list-packages`)
# ---------------------------------------------------------------------------

PKGS_CORE    := gcc make pkgconf-pkg-config glib2-devel kernel-headers ShellCheck
PKGS_GIR     := gobject-introspection-devel
PKGS_ASYNC   := libdex-devel
PKGS_LSP     :=
PKGS_EMBED   := libgccjit-devel
PKGS_NUM     := gmp-devel mpfr-devel
PKGS_LUA     := lua-devel lua-lgi luajit-devel
PKGS_EXTRA   := libffi-devel gtk4-devel
PKGS_SUET    := libffi-devel gobject-introspection-devel
PKGS_TOOLING := lcov american-fuzzy-lop valgrind
PKGS_VERIFY  := z3
PKGS_DEBUG   := gdb
PKGS_EMACS   := emacs
