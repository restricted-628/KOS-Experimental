TARGET = libMP.a
.DEFAULT_GOAL := defaultall
OBJS = players.o maple.o wire.o lan.o rollback.o checkpoint.o replay.o replay_lz4.o
KOS_CFLAGS += $(KOS_CSTD) -Wextra -MD -MP
LOCAL_CLEAN = $(OBJS:.o=.d)
-include $(OBJS:.o=.d)
include $(KOS_BASE)/addons/Makefile.prefab
