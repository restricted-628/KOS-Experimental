# Built for Dreamcast. Run each ELF separately.
include $(KOS_BASE)/addons/libhacc/hacc.mk

all: hacc.elf hacc-mmu.elf

hacc.elf: CPPFLAGS += $(HACC_CPPFLAGS)
hacc-mmu.elf: CPPFLAGS += $(HACC_MMU_CPPFLAGS) -DTEST_MMU

hacc.elf hacc-mmu.elf: main.c Makefile $(KOS_BASE)/addons/libhacc/hacc.mk \
                      $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libPVR.a \
                      $(KOS_BASE)/addons/lib/$(KOS_ARCH)/libsh4zam.a \
                      $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a
	kos-cc $(CPPFLAGS) -Wall -Wextra -Werror -MD -MP -MF $@.d -MT $@ $< -o $@

-include hacc.elf.d hacc-mmu.elf.d

clean:
	$(RM) hacc.elf hacc-mmu.elf hacc.elf.d hacc-mmu.elf.d
