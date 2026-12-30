TARGET = chunk-model.elf
CFLAGS += -Werror
OBJS = main.o gem.o
KOS_GENERATED = gem.c
include $(KOS_BASE)/env/game.mk

CONVERT = $(KOS_BASE)/utils/pvr-model-convert/pvr-model-convert
gem.c: gem.obj $(CONVERT)
	$(CONVERT) --join-strips --emit-c gem $< $@
