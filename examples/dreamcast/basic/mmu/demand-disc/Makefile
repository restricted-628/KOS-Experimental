TARGET = demand-disc.elf
all: $(TARGET)
include $(KOS_BASE)/Makefile.rules
$(TARGET): demand-disc.o $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a
	kos-cc -Wl,-Map,$@.map -o $@ demand-disc.o $(FIBER_ARCHIVE) -Wl,--undefined=_fiber_attach_ex
demand-disc.bin: $(TARGET)
	$(KOS_OBJCOPY) -O binary $< $@
disc: demand-disc.bin
	python3 ../resident-file/make-disc.py $< "$(DISC_DIR)" --scramble "$(KOS_BASE)/utils/scramble/scramble"
