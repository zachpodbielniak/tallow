# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Makefile - target and source orchestration for tallow.
#
# TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
#
#   make                  build libtallow-rt, tallow0 and the self-hosted tallow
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

RT_SRCS := $(sort $(wildcard runtime/*.c))
RT_HDRS := $(sort $(wildcard runtime/*.h))
RT_OBJS := $(patsubst %.c,$(OBJDIR)/%.o,$(RT_SRCS))
RT_STATIC := $(OUTDIR)/lib$(RT_NAME).a
RT_SHARED := $(OUTDIR)/lib$(RT_NAME).so
RT_PC     := $(OUTDIR)/$(RT_NAME).pc

STAGE0_SRCS := $(sort $(wildcard stage0/*.c))
STAGE0_OBJS := $(patsubst %.c,$(OBJDIR)/%.o,$(STAGE0_SRCS))
STAGE0_LIB_OBJS := $(filter-out $(OBJDIR)/stage0/main.o,$(STAGE0_OBJS))
TALLOW0 := $(OUTDIR)/tallow0

# the self-hosted compiler: Tallow sources under compiler/
TALLOWC_SRCS := $(sort $(wildcard compiler/tallowc/*.tlw compiler/tallowc/*/*.tlw))
TALLOWC_MAIN := compiler/tallowc/main.tlw
STD_SRCS     := $(sort $(wildcard std/tallow/*.tlw))
STAGE1_C     := $(OUTDIR)/stage1/tallowc.c
STAGE1       := $(OUTDIR)/stage1/tallow
STAGE2_C     := $(OUTDIR)/stage2/tallowc.c
STAGE2       := $(OUTDIR)/stage2/tallow
STAGE3_C     := $(OUTDIR)/stage3/tallowc.c
TALLOW       := $(OUTDIR)/tallow

# bootstrap/ holds the generated C of tallowc once stage 0 is retired
BOOTSTRAP_C  := $(wildcard bootstrap/tallowc.c)

TEST_SRCS := $(sort $(wildcard tests/stage0/test-*.c tests/runtime/test-*.c tests/test-*.c))
TEST_BINS := $(patsubst tests/%.c,$(OUTDIR)/tests/%,$(TEST_SRCS))
TEST_SUPPORT_SRCS := $(sort $(wildcard tests/support/*.c))
TEST_SUPPORT_OBJS := $(patsubst %.c,$(OBJDIR)/%.o,$(TEST_SUPPORT_SRCS))

VERSION_H := $(OUTDIR)/include/tlw-version.h

.PHONY: all runtime tallow0 stage1 stage2 compiler tests test tests-unit tests-corpus \
        bootstrap-check regen-bootstrap gir install uninstall install-skills uninstall-skills \
        clean distclean help list-packages show-config check-deps fuzz coverage test-gtk \
        test-valgrind tests-sanitize

all: runtime tallow0 compiler

runtime: $(RT_STATIC) $(RT_SHARED) $(RT_PC)
tallow0: $(TALLOW0)

include rules.mk

# keep intermediate objects
.SECONDARY:

-include $(RT_OBJS:.o=.d) $(STAGE0_OBJS:.o=.d) $(TEST_SUPPORT_OBJS:.o=.d) \
         $(patsubst $(OUTDIR)/tests/%,$(OBJDIR)/tests/%.d,$(TEST_BINS))
