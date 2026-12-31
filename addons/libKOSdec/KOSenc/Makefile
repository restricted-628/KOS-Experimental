# Host-only. No KOS environment or cross compiler is required.
.DEFAULT_GOAL := all
BUILD ?= .build
HOST_CC ?= cc
HOST_CFLAGS ?= -O2
PYTHON ?= python3
PREFIX ?= $(HOME)/.local
B := $(abspath $(BUILD))
PACKAGE := $(B)/KOSenc
TOOLS := dk4enc tm2xenc sanenc mp2import adxcheck
LIBEXEC := $(DESTDIR)$(PREFIX)/libexec/KOSenc
BIN := $(DESTDIR)$(PREFIX)/bin

.PHONY: all test install clean
all:
	$(MAKE) -C ../tools all tm2x-tools BUILD="$(B)"
	$(MAKE) -C ../libAFS host BUILD="$(B)/enc-afs"
	$(MAKE) -C ../libACX host BUILD="$(B)/enc-acx"
	$(MAKE) -C ../libKVX host BUILD="$(B)/enc-kvx"
	mkdir -p "$(PACKAGE)"
	cp "$(B)/enc-afs/host/afs" "$(B)/enc-acx/host/acx" "$(B)/enc-kvx/kvxenc" "$(B)/enc-kvx/kvxcheck" \
	    $(addprefix $(B)/,$(TOOLS)) ../tools/sfdmux.py kosenc "$(PACKAGE)/"
	chmod +x "$(PACKAGE)/kosenc"

test: all
	$(MAKE) -C ../libDuck example BUILD="$(B)/enc-duck"
	$(MAKE) -C ../libTM2X example BUILD="$(B)/enc-tm2x"
	$(HOST_CC) $(HOST_CFLAGS) -std=gnu17 -Wall -Wextra -Werror -I../libAHX/include \
	    ../libAHX/tests/parser.c ../libAHX/src/parser.c -o "$(B)/enc-ahx-parser"
	$(PYTHON) -B test_kosenc.py "$(PACKAGE)/kosenc"

install: all
	@set -e; command="$(BIN)/kosenc"; target=../libexec/KOSenc/kosenc; \
	if test -e "$$command" || test -L "$$command"; then \
	    test "$$(readlink "$$command")" = "$$target" || { echo "Refusing to replace $$command" >&2; exit 1; }; \
	fi; \
	mkdir -p "$(LIBEXEC)" "$(BIN)"; \
	for tool in kosenc $(TOOLS) afs acx kvxenc kvxcheck; do \
	    install -m 755 "$(PACKAGE)/$$tool" "$(LIBEXEC)/$$tool"; \
	done; \
	install -m 644 "$(PACKAGE)/sfdmux.py" "$(LIBEXEC)/sfdmux.py"; \
	test -L "$$command" || ln -s "$$target" "$$command"; \
	echo "Installed $$command"

clean:
ifeq ($(B),$(CURDIR)/.build)
	rm -rf .build
else
	rm -rf "$(B)/KOSenc" "$(B)/enc-afs" "$(B)/enc-acx" "$(B)/enc-kvx" \
	    "$(B)/enc-duck" "$(B)/enc-tm2x" "$(B)/enc-ahx-parser"
endif
