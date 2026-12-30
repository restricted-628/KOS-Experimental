# KallistiOS ##version##
#
# Root Makefile
# Copyright (C) 2003 Megan Potter
# Copyright (C) 2024 Falco Girgis
#

$(if ${KOS_BASE},,$(error KallistiOS environment not found. Did you source environ.sh? Please take a look at doc/manual/system.md for setup.))

# Make sure things compile nice and cleanly. We don't necessarily want to push
# these flags out on to user code, but it's a good idea to keep them around for
# compiling all of KOS proper.
# I expect everyone to keep their code warning free. Don't make me add -Werror
# here too. ;-)
KOS_CFLAGS += -Wextra -Wno-deprecated

# Add stuff to SUBDIRS to auto-compile it with the big tree.
SUBDIRS = utils kernel addons # examples

all: subdirs

# Avoid building wrappers and target libraries concurrently under make -j.
_dir_kernel: _dir_utils
_dir_addons: _dir_kernel

clean: clean_subdirs

distclean: clean
	-rm -f lib/$(KOS_ARCH)/*
	-rm -f addons/lib/$(KOS_ARCH)/*

docs:
	doxygen $(KOS_BASE)/doc/Doxyfile

docs_clean:
	-rm -rf $(KOS_BASE)/doc/reference

docs_open: docs
	open $(KOS_BASE)/doc/reference/html/index.html

ifeq ($(wildcard $(KOS_PORTS)/utils/build-all.sh),)
kos-ports_all:
	$(MAKE) -C $(KOS_PORTS) all

kos-ports_clean:
	$(MAKE) -C $(KOS_PORTS) clean
else
kos-ports_all:
	$(KOS_PORTS)/utils/build-all.sh

kos-ports_clean:
	$(KOS_PORTS)/utils/clean-all.sh

kos-ports_distclean: kos-ports_clean
	$(KOS_PORTS)/utils/uninstall-all.sh
endif

all_auto_kos_base:
	$(MAKE) all KOS_BASE=$(CURDIR)

clean_auto_kos_base:
	$(MAKE) clean KOS_BASE=$(CURDIR)

# Build host tools before the target. Libraries stay opt-in at link time.
.PHONY: sdk sdk-rebuild sdk-inputs check-games check-list check-internals
sdk: all
	$(MAKE) -f env/components.mk kos-components

# Reuse each adapter's source checks before removing a working build.
sdk-inputs:
ifeq ($(KOS_ARCH),dreamcast)
	$(MAKE) -C addons/libsh4zam check-inputs
	$(MAKE) -C addons/libLZ4 check-inputs
	$(MAKE) -C addons/libsh4der check-inputs
endif

sdk-rebuild: sdk-inputs
	$(MAKE) -f env/components.mk kos-validate
	$(MAKE) clean
	$(MAKE) -f env/components.mk kos-clean-components
	$(MAKE) sdk

PYTHON ?= python3
check-list:
	@$(PYTHON) -B examples/check.py --list

# Makefile.rules already makes check depend on all.
check:
	$(MAKE) check-games

check-games:
	@$(PYTHON) -B examples/check.py $(CASES)

# For SDK maintainers. Keep implementation-specific probes out of game checks.
check-internals:
	$(MAKE) check-host
	$(MAKE) check-target

.PHONY: check-host check-target
check-host:
	$(PYTHON) tests/check-docs.py
	$(MAKE) -C tests/net-retirement-test test
	$(MAKE) -C addons/libVQ test
	$(MAKE) -C addons/libkosdec kvx-test

check-target:
	$(PYTHON) tests/net-retirement-test/linkage.py --sh --cc "$(KOS_CC)" --ar "$(KOS_AR)" --nm "$(KOS_CC_PREFIX)-nm"
	$(MAKE) -C addons/libOVL
	$(MAKE) -C addons/libVQ dreamcast
	$(MAKE) -C addons/libkosdec kvx-example
	$(MAKE) -C addons/libkosdec kvx-banked
	$(MAKE) -C examples/dreamcast/pvr/vq_shared
	$(MAKE) -C examples/dreamcast/drop-in/overlay
	$(PYTHON) tests/sdk-integration/check.py

include $(KOS_BASE)/Makefile.rules
