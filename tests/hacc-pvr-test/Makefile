# Built for Dreamcast. Run each ELF separately.
include $(KOS_BASE)/addons/libhacc/hacc.mk

all: hacc.elf hacc-mmu.elf

hacc.elf: CPPFLAGS += $(HACC_CPPFLAGS)
hacc-mmu.elf: CPPFLAGS += $(HACC_MMU_CPPFLAGS) -DTEST_MMU

hacc.elf hacc-mmu.elf: main.c $(wildcard ../../addons/libhacc/include/*.h) \
                      $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libPVR.a \
                      $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a
	kos-cc $(CPPFLAGS) -Wall -Wextra -Werror $< -o $@

clean:
	$(RM) hacc.elf hacc-mmu.elf
