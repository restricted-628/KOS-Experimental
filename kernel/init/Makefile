# KallistiOS ##version##
#
# init/Makefile
# (c)2026 Paul Cercueil
#

OBJS = init_flags_default.o

include $(KOS_BASE)/Makefile.prefab

# Applications without KOS_INIT_FLAGS use the mask compiled into this object.
init_flags_default.o: $(KOS_BASE)/include/kos/init.h $(KOS_BASE)/include/kos/init_base.h \
                      $(KOS_BASE)/kernel/arch/$(KOS_ARCH)/include/arch/init_flags.h
