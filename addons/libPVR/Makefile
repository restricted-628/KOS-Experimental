# KallistiOS ##version##
# High-level Dreamcast graphics. The driver owns scene and DMA state.
TARGET = libPVR.a
.DEFAULT_GOAL := defaultall
OBJS = $(patsubst %.c,%.o,$(wildcard src/*.c))
KOS_CFLAGS += $(KOS_CSTD)

src/%.o: src/%.c
	kos-cc $(CFLAGS) $(CPPFLAGS) -MD -MP -c $< -o $@

LOCAL_CLEAN = $(OBJS:.o=.d)
-include $(OBJS:.o=.d)

include $(KOS_BASE)/addons/Makefile.prefab
