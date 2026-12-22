# libppp Makefile
#

TARGET = libppp.a
OBJS = ppp.o pppoe.o lcp.o pap.o chap.o md5.o ipcp.o ipv6cp.o

# Keep -lppp standalone with the existing SDK MD5 implementation.
vpath md5.c ../libkosutils

# Make sure everything compiles nice and cleanly (or not at all).
KOS_CFLAGS += -W -I$(KOS_BASE)/kernel/net -Werror -Wextra $(KOS_CSTD)

# Uncomment the line below to enable all manner of debugging output.
KOS_CFLAGS += -DPPP_DEBUG

include $(KOS_BASE)/addons/Makefile.prefab
