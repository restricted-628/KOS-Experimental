# KallistiOS ##version##
#
# KOS build adapter for the pinned upstream SH4ZAM submodule
# Copyright (C) 2025, 2026 Falco Girgis and SH4ZAM Contributors
#

TARGET = libsh4zam.a
.DEFAULT_GOAL := defaultall

OBJS = .build/shz_version.o \
       .build/sh4/shz_matrix_sh4.o \
       .build/sh4/shz_complex_sh4.o \
       .build/sh4/shz_xmtrx_sh4_asm.o \
       .build/sh4/shz_mem_sh4_c.o \
       .build/sh4/shz_mem_sh4_asm.o \
       .build/sw/shz_complex_sw.o \
       .build/sw/shz_matrix_sw.o \
       .build/sw/shz_xmtrx_sw.o

ifneq ($(MAKECMDGOALS),clean)
ifeq ($(wildcard upstream/include/sh4zam/shz_sh4zam.h),)
$(error SH4ZAM is missing. Run git submodule update --init --recursive from the KOS root)
endif
ifeq ($(wildcard upstream/source/sh4/shz_mem_sh4.c),)
$(error Incompatible SH4ZAM source. Missing upstream/source/sh4/shz_mem_sh4.c. Preserve local edits and use the SDK pin in a separate checkout. See addons/libsh4zam/README.md)
endif
endif

SHZ_HEADERS = $(wildcard upstream/include/sh4zam/*.h \
              upstream/include/sh4zam/inline/*.h \
              upstream/include/sh4zam/inline/sh4/*.h \
              upstream/include/sh4zam/inline/sw/*.h)

KOS_CFLAGS += $(KOS_CSTD) -Wextra -DSHZ_TLS_MODEL=SHZ_TLS_IMPLICIT

# Keep the numerically tested default. Debug builds can select -Og explicitly.
SHZ_FFT_CFLAGS ?= -O2
.build/sh4/shz_complex_sh4.o: override CFLAGS += $(SHZ_FFT_CFLAGS)

$(OBJS): Makefile $(SHZ_HEADERS)

# Keep artifacts out of the upstream checkout; no source patching at build time.
.build/%.o: upstream/source/%.c
	mkdir -p $(@D)
	kos-cc $(CFLAGS) $(CPPFLAGS) -MD -MP -c $< -o $@

# Both upstream memory units have the same basename.
.build/sh4/shz_mem_sh4_c.o: upstream/source/sh4/shz_mem_sh4.c
	mkdir -p $(@D)
	kos-cc $(CFLAGS) $(CPPFLAGS) -MD -MP -c $< -o $@

.build/%_asm.o: upstream/source/%.s
	mkdir -p $(@D)
	kos-as $< -o $@

LOCAL_CLEAN = $(OBJS:.o=.d)
-include $(OBJS:.o=.d)

include $(KOS_BASE)/addons/Makefile.prefab
