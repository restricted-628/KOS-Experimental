TARGET = asset-pack.elf
OBJS = main.o messages.o
KOS_COMPONENTS = AFS
KOS_GENERATED = messages.afs messages.c
CFLAGS += -Werror
include $(KOS_BASE)/env/game.mk

AFS_DIR = $(KOS_BASE)/addons/libkosdec/libAFS
AFS = $(AFS_DIR)/.build/host/afs
BIN2C = $(KOS_BASE)/utils/bin2c/bin2c

$(AFS): kos-refresh-components
	$(MAKE) -C $(AFS_DIR) host

# Pack order is the resource ID used by the game.
messages.afs: title.txt start.txt $(AFS) Makefile
	@set -e; tmp=$$(mktemp -d ./.pack.XXXXXX); \
	    trap 'rm -f "$$tmp/$@"; rmdir "$$tmp"' EXIT; \
	    $(AFS) pack "$$tmp/$@" title.txt start.txt; \
	    mv "$$tmp/$@" $@

messages.c: messages.afs $(BIN2C)
	$(BIN2C) $< $@ messages
