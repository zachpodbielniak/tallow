# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Makefile - target and source orchestration for tallow.
#
# TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
#
#   make                  build libtallow-rt and tallow (from bootstrap/tallowc.c)
#   make tests            build and run the hermetic test suite
#   make bootstrap-check  prove the self-hosted compiler reaches a fixpoint
#   make install          install binaries, runtime, headers and the std library
#   make install-skills   install the /tallow agent skill
#   make list-packages    print the Fedora build packages
#   make help             list every target

include config.mk

.DEFAULT_GOAL := all

# ---------------------------------------------------------------------------
# Sources
# ---------------------------------------------------------------------------

RT_SRCS := $(sort $(wildcard src/runtime/*.c))
# tlw-compat.h is the runtime's own: not installed, not in the GIR
RT_HDRS := $(filter-out src/runtime/tlw-compat.h,$(sort $(wildcard src/runtime/*.h)))
RT_OBJS := $(patsubst %.c,$(OBJDIR)/%.o,$(RT_SRCS))
# tallow.num's types exist only in a runtime built with GMP and MPFR
ifeq ($(HAVE_GMP),1)
RT_GIR_HDRS := $(filter-out src/runtime/tlw-gdb.h,$(RT_HDRS))
RT_GIR_SRCS := $(filter-out src/runtime/tlw-gdb.c,$(RT_SRCS))
else
RT_GIR_HDRS := $(filter-out src/runtime/tlw-num.h src/runtime/tlw-gdb.h,$(RT_HDRS))
RT_GIR_SRCS := $(filter-out src/runtime/tlw-num.c src/runtime/tlw-gdb.c,$(RT_SRCS))
endif
RT_STATIC := $(OUTDIR)/lib$(RT_NAME).a
RT_SHARED := $(OUTDIR)/$(call shlib,$(RT_NAME))
RT_PC     := $(OUTDIR)/$(RT_NAME).pc
# NAME-uninstalled.pc: pkg-config prefers them when PKG_CONFIG_PATH names
# the build directory, so a host builds against this tree without installing
RT_PC_UNINST := $(OUTDIR)/$(RT_NAME)-uninstalled.pc

# libtallow: the compiler as a GObject library, written in Tallow
# (src/compiler/libtallow/). lib.tlw is rendered into tlwlib.c and, with
# --public-header, into the installed API header src/libtallow/tallow-api.h
# (tracked: hosts build with -Isrc/libtallow alone; the build refreshes it)
LIB_NAME    := tallow-$(API_VERSION)
LIB_TLW     := $(sort $(wildcard src/compiler/libtallow/*.tlw))
LIB_API_H   := src/libtallow/tallow-api.h
LIB_HDRS    := src/libtallow/tallow.h src/libtallow/tallow-compiler.h src/libtallow/tallow-module.h $(LIB_API_H)
LIB_GEN_C   := $(OUTDIR)/libtallow/tlwlib.c
LIB_GEN_H   := $(OUTDIR)/libtallow/tallow-api.h
LIB_OBJS    := $(OBJDIR)/libtallow/tlwlib.o
LIB_SHARED  := $(OUTDIR)/$(call shlib,$(LIB_NAME))
LIB_PC      := $(OUTDIR)/$(LIB_NAME).pc
LIB_PC_UNINST := $(OUTDIR)/$(LIB_NAME)-uninstalled.pc

# tallow-watch: the host behind `tallow run --watch` (links libtallow)
# (Tallow: it imports libtallow through the Tallow-1.0 GIR that rendering
# lib.tlw writes beside tlwlib.c)
LIB_GEN_GIR := $(OUTDIR)/libtallow/Tallow-$(API_VERSION).gir
WATCH_SRC   := src/watch/tallow-watch.tlw
WATCH_GEN_C := $(OUTDIR)/watch/tallow-watch.c
WATCH_OBJS  := $(OBJDIR)/watch/tallow-watch.o
WATCH       := $(OUTDIR)/tallow-watch
# suet, the bytecode VM (tallow 0.22): tallow-suet (the program `tallow
# run --backend=suet` and `tallow repl` hand over to) and libtallow-suet,
# both from the Tallow sources under src/compiler/suet/ (rendered by the
# stage-2 tallow) and the C foreign-call engine under src/suet/. The
# library is api.tlw (0.28): rendered into tlwsuet.c and, with
# --public-header, into the installed src/libtallow-suet/tallow-suet-api.h
# (tracked, refreshed by the build); tallow-suet.h includes it and the
# hand-written tallow-suet-abi.h. tlwsuet.h, the internal header the tests
# use, is the -H header of suet/lib.tlw
SUET_TLW      := $(sort $(wildcard src/compiler/suet/*.tlw))
SUET_DISPATCH := $(OUTDIR)/suet/suet-dispatch.c
SUET_GEN_C    := $(OUTDIR)/suet/tallow-suet.c
SUET_OBJS     := $(OBJDIR)/suet/tallow-suet.o $(OBJDIR)/src/suet/suet-rt.o \
                 $(OBJDIR)/suet/suet-dispatch.o
SUET          := $(OUTDIR)/tallow-suet
SUETLIB_NAME  := tallow-suet-$(API_VERSION)
SUETLIB_GEN_C := $(OUTDIR)/libtallow-suet/tlwsuet.c
SUETLIB_GEN_API := $(OUTDIR)/libtallow-suet/tallow-suet-api.h
SUETLIB_GEN_H := $(OUTDIR)/libtallow-suet/tlwsuet.h
SUETLIB_GEN_HC := $(OUTDIR)/libtallow-suet/tlwsuet-internal.c
SUETLIB_API_H := src/libtallow-suet/tallow-suet-api.h
SUETLIB_HDRS  := src/libtallow-suet/tallow-suet.h $(SUETLIB_API_H) src/libtallow-suet/tallow-suet-abi.h
SUETLIB_OBJS  := $(OBJDIR)/libtallow-suet/tlwsuet.o $(OBJDIR)/src/suet/suet-rt.o $(OBJDIR)/suet/suet-dispatch.o
SUETLIB_SHARED := $(OUTDIR)/$(call shlib,$(SUETLIB_NAME))
SUETLIB_STATIC := $(OUTDIR)/lib$(SUETLIB_NAME).a
SUETLIB_PC    := $(OUTDIR)/$(SUETLIB_NAME).pc
SUETLIB_PC_UNINST := $(OUTDIR)/$(SUETLIB_NAME)-uninstalled.pc
ifeq ($(HAVE_FFI),1)
SUET_TARGETS  := $(SUET) $(SUETLIB_SHARED) $(SUETLIB_STATIC) $(SUETLIB_PC) $(SUETLIB_PC_UNINST)
endif

# the self-hosted compiler: Tallow sources under src/compiler/
TALLOWC_SRCS := $(sort $(wildcard src/compiler/tallowc/*.tlw src/compiler/tallowc/*/*.tlw))
TALLOWC_MAIN := src/compiler/tallowc/main.tlw
STD_SRCS     := $(sort $(wildcard std/tallow/*.tlw))
# tallow.extras.*: libraries beyond the core, installed under std/tallow/extras/
EXTRAS_TUI_SRCS := $(sort $(wildcard std/tallow/extras/tui/*.tlw))
STAGE1_C     := $(OUTDIR)/stage1/tallowc.c
STAGE1       := $(OUTDIR)/stage1/tallow
STAGE2_C     := $(OUTDIR)/stage2/tallowc.c
STAGE2       := $(OUTDIR)/stage2/tallow
STAGE3_C     := $(OUTDIR)/stage3/tallowc.c
TALLOW       := $(OUTDIR)/tallow

# bootstrap/tallowc.c: the generated C of tallowc that starts the chain
BOOTSTRAP_C  := bootstrap/tallowc.c

TEST_SRCS := $(sort $(wildcard tests/runtime/test-*.c tests/libtallow/test-*.c tests/test-*.c))
ifeq ($(HAVE_FFI),1)
TEST_SRCS += $(sort $(wildcard tests/libtallow-suet/test-*.c))
endif
TEST_BINS := $(patsubst tests/%.c,$(OUTDIR)/tests/%,$(TEST_SRCS))
TEST_SUPPORT_SRCS := $(sort $(wildcard tests/support/*.c))
TEST_SUPPORT_OBJS := $(patsubst %.c,$(OBJDIR)/%.o,$(TEST_SUPPORT_SRCS))

VERSION_H := $(OUTDIR)/include/tlw-version.h

.PHONY: all runtime libtallow stage1 stage2 compiler tests test tests-unit tests-corpus \
        bootstrap-check regen-bootstrap gir install uninstall install-skills uninstall-skills \
        clean distclean help list-packages show-config check-deps fuzz coverage test-gtk \
        test-valgrind tests-sanitize examples suet test-emacs test-self fuzz-self verify-self FORCE

all: runtime compiler libtallow suet

runtime: $(RT_STATIC) $(RT_SHARED) $(RT_PC) $(RT_PC_UNINST)

libtallow: $(LIB_SHARED) $(LIB_PC) $(LIB_PC_UNINST) $(WATCH)

suet: $(SUET_TARGETS)

include rules.mk

# keep intermediate objects
.SECONDARY:

-include $(RT_OBJS:.o=.d) $(LIB_OBJS:.o=.d) $(SUET_OBJS:.o=.d) $(SUETLIB_OBJS:.o=.d) $(TEST_SUPPORT_OBJS:.o=.d) \
         $(patsubst $(OUTDIR)/tests/%,$(OBJDIR)/tests/%.d,$(TEST_BINS))
