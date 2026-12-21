# Local, hosting and joining use the same game.
TARGET = beacon.elf
LIB = $(KOS_BASE)/addons/lib/dreamcast/libMP.a
LAN = beacon-host.elf beacon-guest.elf
ROLLBACK = beacon-rollback-host.elf beacon-rollback-guest.elf
.PHONY: all lan rollback replay clean run dist
all: $(TARGET)
lan: $(LAN)
rollback: $(ROLLBACK)
replay: beacon-replay.elf

include $(KOS_BASE)/Makefile.rules

beacon-host.elf beacon-rollback-host.elf: KOS_CFLAGS += -DBEACON_HOST
beacon-guest.elf beacon-rollback-guest.elf: KOS_CFLAGS += -DBEACON_GUEST
$(ROLLBACK): KOS_CFLAGS += -DBEACON_ROLLBACK
beacon-replay.elf: KOS_CFLAGS += -DBEACON_REPLAY
beacon-replay.elf: $(KOS_BASE)/addons/lib/dreamcast/libLZ4.a
beacon-replay.elf: EXTRA_LIBS = -lLZ4
$(TARGET) $(LAN) $(ROLLBACK) beacon-replay.elf: beacon.c $(LIB) $(KOS_BASE)/addons/include/kos/multiplayer.h
	kos-cc -Wextra -o $@ beacon.c -lMP $(EXTRA_LIBS)

run: $(TARGET)
	$(KOS_LOADER) $(TARGET)
clean:
	rm -f $(TARGET) $(LAN) $(ROLLBACK) beacon-replay.elf
dist: $(TARGET)
	$(KOS_STRIP) $(TARGET)
