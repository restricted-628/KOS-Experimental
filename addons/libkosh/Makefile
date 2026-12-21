# libkosh for KallistiOS ##version##
#
# Makefile
# (c)2002 Megan Potter

TARGET = libkosh.a
.DEFAULT_GOAL := defaultall
OBJS = builtin.o chdir.o kosh.o input.o command.o console.o serial.o debug.o process.o
KOS_CFLAGS += $(KOS_CSTD) -Iinclude -MD -MP
LOCAL_CLEAN = $(OBJS:.o=.d)
-include $(OBJS:.o=.d)

include $(KOS_BASE)/addons/Makefile.prefab

# KOS installs public addon headers on the system include path.
$(OBJS): Makefile
