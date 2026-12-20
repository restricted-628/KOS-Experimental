# KallistiOS ##version##
#
# basic/threading/tls/Makefile
# Copyright (C) 2009 Lawrence Sebald
#

TARGET = tls_test.elf
OBJS = tls_test.o

all: $(TARGET)

tls_test.o: ../../../common/quit.h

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

