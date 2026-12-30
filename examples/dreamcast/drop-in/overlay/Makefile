TARGET = overlay.elf
MEMBERS = bonus.c
PYTHON ?= python3
.PHONY: all clean run dist
all: $(TARGET)
include $(KOS_BASE)/Makefile.rules

BUILDER = $(KOS_BASE)/utils/kos-overlay/embedded.py
OVL = $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libOVL.a
$(OVL):
	$(MAKE) -C $(KOS_BASE)/addons/libOVL

$(TARGET): main.c $(MEMBERS) Makefile $(BUILDER) $(OVL) $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a
	$(PYTHON) -B $(BUILDER) --output $@ --resident main.c $(MEMBERS)

run: $(TARGET)
	$(KOS_LOADER) $(TARGET)

dist: $(TARGET)
	$(KOS_STRIP) $(TARGET)

clean:
	$(RM) $(TARGET)
