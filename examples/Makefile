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
DIRS := $(filter-out $(ROOT)/library/% $(ROOT)/basic/overlay $(ROOT)/pvr/overlay_banks \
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
DROP_IN := $(addprefix $(ROOT)/drop-in/,local-players settings save-payload menu-sound \
           overlay pvr-frame chunk-model graphics asset-pack pvm-disc voice-bank)

# Native comparisons and their SDK counterparts. Keep this set independent
# of the optional GL, media, language and game framework ports.
SHOWCASE := $(addprefix $(ROOT)/,basic/dma/speedtest basic/threading/general \
            basic/threading/fiber-service-queue cdrom/backend-defaults \
            maple/controller-snapshot video/multibuffer pvr/pvrmark \
            pvr/pvrmark_strips pvr/pvrmark_strips_direct pvr/strided_texture \
            pvr/material_gallery pvr/parallax_showcase pvr/sh4der_chunk \
            pvr/texture_render pvr/vq_compact pvr/yuv_converter/YUV420 \
            pvr/yuv_converter/YUV422 sound/adx-fiber sound/stream_lr_test)

ifneq ($(filter-out $(SDK),$(SHOWCASE)),)
$(error Unknown or external showcase example: $(filter-out $(SDK),$(SHOWCASE)))
endif

ifneq ($(filter-out $(SDK),$(DROP_IN)),)
$(error Unknown or external drop-in example: $(filter-out $(SDK),$(DROP_IN)))
endif

.PHONY: all sdk ports starter drop-in showcase flycast list clean dist $(DIRS)

# The ordinary example build needs no ports. Explicit all includes them.
.DEFAULT_GOAL := sdk
all: sdk ports
sdk: $(SDK)
ports: $(PORTS)
starter: $(STARTER)
drop-in: $(DROP_IN)
showcase: $(SHOWCASE)

# Explicit alternatives leave the hardware executables intact.
flycast:
	$(MAKE) -C $(ROOT)/basic/dma/speedtest flycast
	$(MAKE) -C $(ROOT)/pvr/yuv_converter/YUV422 flycast

list:
	@printf 'sdk %s\n' $(SDK)
	@printf 'ports %s\n' $(PORTS)

# Propagate failures through make, including parallel builds. Use -k to
# continue after a failure without sharing an error counter between jobs.
# Keep directories parallel, but preserve prerequisite order inside each
# example's all target. Many recipes remove the old ELF before relinking.
$(DIRS):
	$(MAKE) -C $@ --eval='.NOTPARALLEL: all' all_$(KOS_SUBARCH)

clean dist:
	@for dir in $(DIRS); do \
		$(MAKE) -C $$dir $@; \
	done
