# KallistiOS ##version##
TARGET = overlay-banks.elf
OBJS = overlay-banks.o
ifeq ($(CHECK_PIXELS),1)
TARGET = overlay-banks-check.elf
OBJS = overlay-banks-check.o
endif
CONVERT = $(KOS_BASE)/utils/pvr-model-convert/pvr-model-convert
HOST_CC ?= cc
.PHONY: all clean
BANKS = a.bin b.bin bad.bin indexed.bin
all: $(TARGET) $(BANKS)
include $(KOS_BASE)/Makefile.rules

$(CONVERT): $(CONVERT).c $(KOS_BASE)/addons/include/dc/pvr_chunk_model_table.h
	$(MAKE) -C $(KOS_BASE)/utils/pvr-model-convert CC="$(HOST_CC)"

assets.h $(BANKS) &: cook.py $(CONVERT) $(KOS_BASE)/utils/kos-overlay/bank.py \
                     $(KOS_BASE)/addons/libLZ4/upstream/lib/lz4.c \
                     $(KOS_BASE)/addons/libLZ4/upstream/lib/lz4.h
	HOST_CC="$(HOST_CC)" python3 -B cook.py $(CONVERT)

overlay-banks-check.o: overlay-banks.c assets.h
	kos-cc $(CFLAGS) $(CPPFLAGS) -DBANK_CHECK_PIXELS -c $< -o $@
overlay-banks.o: assets.h
$(TARGET): $(OBJS) $(KOS_BASE)/addons/lib/dreamcast/libOVL.a $(KOS_BASE)/addons/lib/dreamcast/libPVR.a
	kos-cc -o $@ $(OBJS) -lPVR -lOVL -lLZ4

clean:
	-rm -f overlay-banks.elf overlay-banks-check.elf overlay-banks.o overlay-banks-check.o assets.h $(BANKS)
