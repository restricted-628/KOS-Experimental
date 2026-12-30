TARGET = pvm-disc.elf
KOS_GENERATED = tile.pvr tiles.pvm
CFLAGS += -Werror
include $(KOS_BASE)/env/game.mk

PACK = $(KOS_BASE)/utils/pvrtex/pvm.py
MKDCDISC ?= mkdcdisc
all: tiles.pvm

tile.pvr: tile.py
	$(PYTHON) $<

tiles.pvm: tile.pvr $(PACK) Makefile
	@set -e; tmp=$$(mktemp -d ./.pack.XXXXXX); \
	    trap 'rm -f "$$tmp/$@"; rmdir "$$tmp"' EXIT; \
	    $(PYTHON) $(PACK) --direct "$$tmp/$@" 0=$<; \
	    mv "$$tmp/$@" $@

.PHONY: disc
disc: all
	$(MKDCDISC) -N -e $(TARGET) -f tiles.pvm -o pvm-disc.cdi
