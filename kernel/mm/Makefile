# KallistiOS ##version##
#
# mm/Makefile
# (c)2000-2001 Megan Potter
#

OBJS = mm.o heap.o vm.o vm-io.o vm-process.o vm-elf.o vm-demand.o vm-demand-return.o

SUBDIRS =

include $(KOS_BASE)/Makefile.prefab

vm.o vm-demand.o vm-process.o vm-io.o: vm-file-internal.h $(KOS_BASE)/include/kos/vm.h
vm.o vm-demand.o: vm-internal.h
vm-process.o vm-elf.o: vm-image.h vm-file-internal.h $(KOS_BASE)/include/kos/vm_process.h
