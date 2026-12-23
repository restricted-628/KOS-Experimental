# KallistiOS ##version##
# High-level Dreamcast graphics. The driver owns scene and DMA state.
TARGET = libPVR.a
.DEFAULT_GOAL := defaultall
OBJS = $(patsubst %.c,%.o,$(wildcard src/*.c))
# Only archive the compatibility objects when the pinned API is present.
PVRX_OBJS = src/pvrx.o src/pvrx_transfer.o
ifeq ($(wildcard ../libsh4der/upstream/include/sh4der_pvrx.h),)
OBJS := $(filter-out $(PVRX_OBJS),$(OBJS))
else
$(PVRX_OBJS): CPPFLAGS += -DSH4DER_PVRX_HAVE_RTT -I../libhacc/include
endif
KOS_CFLAGS += $(KOS_CSTD)

src/%.o: src/%.c
	kos-cc $(CFLAGS) $(CPPFLAGS) -MD -MP -c $< -o $@

LOCAL_CLEAN = $(OBJS:.o=.d)
-include $(OBJS:.o=.d)

include $(KOS_BASE)/addons/Makefile.prefab
