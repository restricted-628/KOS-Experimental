#
# DMA speedtest program
# Copyright (C) 2025 Paul Cercueil
#

TARGET = speedtest.elf
OBJS = speedtest.o

all: $(TARGET)

.PHONY: flycast
flycast: speedtest-pvr.elf

speedtest-pvr.elf: speedtest.c
	kos-cc -DPVR_ONLY=1 -o $@ $<

include $(KOS_BASE)/Makefile.rules

clean: rm-elf
	-rm -f $(OBJS)

rm-elf:
	-rm -f $(TARGET) speedtest-pvr.elf

run: $(TARGET)
	$(KOS_LOADER) $(TARGET)

$(TARGET): $(OBJS)
	kos-cc -o $@ $^
