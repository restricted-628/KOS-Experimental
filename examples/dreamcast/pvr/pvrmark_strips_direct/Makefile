#
# PVRMark-Strips-Direct
# (c)2002 Megan Potter
#   

TARGET = pvrmark_strips_direct.elf
OBJS = pvrmark_strips_direct.o

all: $(TARGET)

$(OBJS): ../pvrmark/benchmark.h

include $(KOS_BASE)/Makefile.rules

clean: rm-elf
	-rm -f $(OBJS)

rm-elf:
	-rm -f $(TARGET)

$(TARGET): $(OBJS)
	kos-cc -o $(TARGET) $(OBJS)

run: $(TARGET)
	$(KOS_LOADER) $(TARGET)

dist: $(TARGET)
	-rm -f $(OBJS)
	$(KOS_STRIP) $(TARGET)

