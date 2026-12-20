TARGET = libKUI.a
.DEFAULT_GOAL := defaultall
OBJS = kui.o draw.o dialog.o inspector.o timeline.o
KOS_CFLAGS += $(KOS_CSTD) -MD -MP
LOCAL_CLEAN = $(OBJS:.o=.d)
-include $(OBJS:.o=.d)

include $(KOS_BASE)/addons/Makefile.prefab

# KOS installs public addon headers on the system include path.
$(OBJS): Makefile
