# KallistiOS ##version##
#
# Host-side shared G1 ownership tests.
# Copyright (C) 2026 Joseph Black

CC ?= cc
CFLAGS ?= -O2
include ../Makefile.host-test
ROOT := ../..
INCLUDES := -Iinclude -I$(ROOT)/kernel/arch/dreamcast/hardware
TARGET := g1-bus-test
OBJS := g1-bus-test.o g1_bus.o

.PHONY: all clean test

all: test

g1_bus.o: $(ROOT)/kernel/arch/dreamcast/hardware/g1_bus.c g1-bus-test-shim.h
	$(CC) $(CFLAGS) $(INCLUDES) -include g1-bus-test-shim.h -c -o $@ $<

g1-bus-test.o: g1-bus-test.c g1-bus-test-shim.h
	$(CC) $(CFLAGS) $(INCLUDES) -include g1-bus-test-shim.h -c -o $@ $<

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS)

$(TARGET)-naomi: g1-bus-test.c $(ROOT)/kernel/arch/dreamcast/hardware/g1_bus.c \
                 g1-bus-test-shim.h $(ROOT)/kernel/arch/dreamcast/hardware/g1_bus.h
	$(CC) $(CFLAGS) $(INCLUDES) -D__NAOMI__ -include g1-bus-test-shim.h $(filter %.c,$^) -o $@

$(OBJS): $(ROOT)/kernel/arch/dreamcast/hardware/g1_bus.h

test: $(TARGET) $(TARGET)-naomi
	./$(TARGET)
	./$(TARGET) --irq-restore-failure
	./$(TARGET)-naomi

clean:
	$(RM) $(TARGET) $(TARGET)-naomi $(OBJS)
	$(RM) -r $(TARGET).dSYM $(TARGET)-naomi.dSYM
