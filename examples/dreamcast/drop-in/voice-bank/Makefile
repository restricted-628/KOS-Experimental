TARGET = voice-bank.elf
OBJS = main.o voices.o
KOS_COMPONENTS = ACX AHX
KOS_GENERATED = silence.ahx voices.acx voices.c
CFLAGS += -Werror
include $(KOS_BASE)/env/game.mk

ACX_DIR = $(KOS_BASE)/addons/libKOSdec/libACX
ACX = $(ACX_DIR)/.build/host/acx
BIN2C = $(KOS_BASE)/utils/bin2c/bin2c
VOICE ?= silence.ahx

$(ACX): kos-refresh-components
	$(MAKE) -C $(ACX_DIR) host

silence.ahx: silence.py
	$(PYTHON) $<

voices.acx: $(VOICE) $(ACX) Makefile
	@set -e; tmp=$$(mktemp -d ./.pack.XXXXXX); \
	    trap 'rm -f "$$tmp/$@"; rmdir "$$tmp"' EXIT; \
	    $(ACX) pack "$$tmp/$@" $(VOICE); \
	    mv "$$tmp/$@" $@

voices.c: voices.acx $(BIN2C)
	$(BIN2C) $< $@ voices
