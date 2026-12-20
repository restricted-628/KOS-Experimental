# KallistiOS ##version##
#
# examples/dreamcast/Makefile
# Copyright (C) 2003 Megan Potter
# Copyright (C) 2024 Andy Barajas
# Copyright (C) 2024 Paul Cercueil
#

# Package builders need new output directories. The library sample builds
# its own two modules in dependency order.
ROOT := $(KOS_ARCH)
ifeq ($(ROOT),)
$(error Source the KOS environment before building examples)
endif
get_subdirs = $(foreach d,$(wildcard $(1)/*),$(if $(wildcard $(d)/Makefile),$(d)) $(call get_subdirs,$(d)))
DIRS := $(filter-out $(ROOT)/library/% $(ROOT)/basic/overlay \
        $(ROOT)/basic/mmu/resident-exec,$(call get_subdirs,$(ROOT)))

# These consumers require libraries or tools outside this SDK.
EXTERNAL := cpp/clock cpp/dcplib cpp/gltest cpp/modplug_test gldc/% \
            lua/% micropython mruby/% network/lftpd parallax/% png \
            pvr/bumpmap pvr/modifier_volume_tex pvr/modifier_volume_zclip \
            pvr/pvr_rtt_sized raylib/% sdl/% sound/ghettoplay-vorbis \
            sound/hello-adx sound/hello-mp3 sound/hello-ogg sound/hello-opus \
            sound/multi-stream tsunami/% vmu/vmu_beep
PORTS := $(filter $(addprefix $(ROOT)/,$(EXTERNAL)),$(DIRS))
SDK := $(filter-out $(PORTS),$(DIRS))
STARTER := $(addprefix $(ROOT)/,hello basic/first-frame \
           basic/threading/fiber-service-queue cdrom/backend-defaults \
           maple/controller-snapshot pvr/render_ticket pvr/chunk_asset \
           sound/stream-status)

.PHONY: all sdk ports starter list clean dist $(DIRS)

all: sdk ports
sdk: $(SDK)
ports: $(PORTS)
starter: $(STARTER)

list:
	@printf 'sdk %s\n' $(SDK)
	@printf 'ports %s\n' $(PORTS)

# Propagate failures through make, including parallel builds. Use -k to
# continue after a failure without sharing an error counter between jobs.
$(DIRS):
	$(MAKE) -C $@ all_$(KOS_SUBARCH)

clean dist:
	@for dir in $(DIRS); do \
		$(MAKE) -C $$dir $@; \
	done
