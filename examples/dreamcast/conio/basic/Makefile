# KallistiOS ##version##
#
# conio/basic/Makefile
# (c)2002 Megan Potter
#

TARGET = basic.elf
OBJS = basic.o

all: $(TARGET)

basic.o: ../../common/quit.h

include $(KOS_BASE)/Makefile.rules

clean: rm-elf
	-rm -f $(OBJS)

rm-elf:
	-rm -f $(TARGET)

$(TARGET): $(OBJS) 
	kos-cc -o $(TARGET) $(OBJS) -lconio

run: $(TARGET)
	$(KOS_LOADER) $(TARGET)

dist: $(TARGET)
	-rm -f $(OBJS)
	$(KOS_STRIP) $(TARGET)
