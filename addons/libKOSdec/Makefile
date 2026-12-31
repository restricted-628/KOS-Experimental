.DEFAULT_GOAL := all
# Preserve ADX-first builds. The movie bundle stages the two standalone
# dependencies as well as the player. Keep recursive build trees distinct.
.PHONY: duck duck-test duck-sanitize duck-install tm2x tm2x-test tm2x-sanitize tm2x-install tm2x-examples
media_goal = $(if $(findstring -,$@),$(lastword $(subst -, ,$@)),sh4)
media_build = $(if $(BUILD),BUILD=$(abspath $(BUILD))/$(1))
.PHONY: kvx kvx-host kvx-test kvx-sanitize kvx-example kvx-banked kvx-install
kvx kvx-host kvx-test kvx-sanitize kvx-example kvx-banked kvx-install:
	$(MAKE) -C libKVX $(media_goal) $(call media_build,kvx)
duck duck-test duck-sanitize duck-install:
	$(MAKE) -C libDuck $(media_goal) $(call media_build,duck)
tm2x tm2x-test tm2x-sanitize tm2x-install:
	$(MAKE) -C libDuck $(media_goal) $(call media_build,duck)
	$(MAKE) -C libAFS $(media_goal) $(call media_build,afs)
	$(MAKE) -C libTM2X $(media_goal) $(call media_build,tm2x)
tm2x-examples:
	$(MAKE) -C libDuck example-sh4 $(call media_build,duck)
	$(MAKE) -C libTM2X example-sh4 $(call media_build,tm2x)

.PHONY: all sh4 test sanitize install clean tools tools-test tools-sanitize
all: sh4
sh4 test sanitize install:
	$(MAKE) -C libADX $@
clean:
	$(MAKE) -C libADX clean
	$(MAKE) -C tools clean
	$(MAKE) -C KOSenc clean
tools:
	$(MAKE) -C tools all
tools-test:
	$(MAKE) -C tools test
tools-sanitize:
	$(MAKE) -C tools sanitize

# Opt-in audio and movie bundle. Match headers and archives in one build.
SH_CC ?= kos-cc
AHX_SYNTH ?= fipr
media_root = $(if $(BUILD),$(abspath $(BUILD)),$(CURDIR)/.build/media)
# Opt-in complete SDK set. Keep the existing narrow targets independent.
.PHONY: codecs codecs-install
codecs codecs-install:
	$(MAKE) -C libADX $(media_goal) BUILD="$(media_root)/adx"
	$(MAKE) -C libAHX $(media_goal) BUILD="$(media_root)/ahx"
	$(MAKE) -C libMP2 $(media_goal) BUILD="$(media_root)/mp2"
	$(MAKE) -C libDuck $(media_goal) BUILD="$(media_root)/duck"
	$(MAKE) -C libAFS $(media_goal) BUILD="$(media_root)/afs"
	$(MAKE) -C libACX $(media_goal) BUILD="$(media_root)/acx"
	$(MAKE) -C libTM2X $(media_goal) BUILD="$(media_root)/tm2x"
	$(MAKE) -C libSFD $(media_goal) BUILD="$(media_root)/sfd"
	$(MAKE) -C libKVX $(media_goal) BUILD="$(media_root)/kvx"

.PHONY: media media-install media-test media-example
media media-install:
	$(MAKE) -C libADX $(media_goal) BUILD="$(media_root)/adx"
	$(MAKE) -C libAHX $(media_goal) BUILD="$(media_root)/ahx"
	$(MAKE) -C libSFD $(media_goal) BUILD="$(media_root)/sfd"
media-test:
	$(MAKE) -C libAHX test player-test BUILD="$(media_root)/ahx"
	$(MAKE) -C libADX test BUILD="$(media_root)/adx"
	$(MAKE) -C libSFD test system-test queue-test $(if $(AV_FIXTURES),playback-test managed-playback-test) BUILD="$(media_root)/sfd"
.PHONY: media-stress
media-stress: media_flags = -DMEDIA_STRESS=1
media-example media-stress: media
	$(SH_CC) -std=gnu17 -Wall -Wextra -Werror $(media_flags) -IlibADX/include -IlibAHX/include -IlibSFD/include \
	    libSFD/tests/media_group.c "$(media_root)/sfd/sh4/libSFD.a" \
	    "$(media_root)/ahx/$(AHX_SYNTH)/sh4/libAHX.a" "$(media_root)/adx/sh4/libADX.a" \
	    -o "$(media_root)/$(if $(filter media-stress,$@),media-stress,media-group).elf"

.PHONY: media-queue media-single media-qvga media-sfd media-sfd-qvga media-sfd-640x448 media-480x336 media-640x448 media-640x480
SFD_VBLANK_LEAD ?= 0
SFD_PICTURE_SLOTS ?= 5
SFD_PROFILE_SECONDS ?= 0
SFD_OIX ?= 0
SFD_OIX_PAGE_KIB ?= 4
oix_suffix = $(if $(filter 1,$(SFD_OIX)),-oix$(if $(filter 64 1024,$(SFD_OIX_PAGE_KIB)),-$(SFD_OIX_PAGE_KIB)k))
media-sfd-qvga: queue_flags = -DSFD_SINGLE_MOVIE -DSFD_QVGA -DSFD_ONE_TRACK
media-sfd-640x448: queue_flags = -DSFD_SINGLE_MOVIE -DSFD_640X448 -DSFD_ONE_TRACK
media-sfd: queue_flags = -DSFD_SINGLE_MOVIE -DSFD_480X336 -DSFD_ONE_TRACK
media-480x336: queue_flags = -DSFD_SINGLE_MOVIE -DSFD_480X336
media-640x448: queue_flags = -DSFD_SINGLE_MOVIE -DSFD_640X448
media-640x480: queue_flags = -DSFD_SINGLE_MOVIE -DSFD_640X480
media-qvga: queue_flags = -DSFD_SINGLE_MOVIE -DSFD_QVGA
media-single: queue_flags = -DSFD_SINGLE_MOVIE
media-queue media-single media-qvga media-sfd media-sfd-qvga media-sfd-640x448 media-480x336 media-640x448 media-640x480: media
	$(SH_CC) $(queue_flags) -DSFD_OIX=$(SFD_OIX) -DSFD_OIX_PAGE_KIB=$(SFD_OIX_PAGE_KIB) \
	    -DSFD_VBLANK_LEAD=$(SFD_VBLANK_LEAD) -DSFD_PROFILE_SECONDS=$(SFD_PROFILE_SECONDS) \
	    -DSFD_PICTURE_SLOTS=$(SFD_PICTURE_SLOTS) -O2 -std=gnu17 -Wall -Wextra -Werror -IlibADX/include -IlibSFD/include \
	    libSFD/examples/video/queue.c "$(media_root)/sfd/sh4/libSFD.a" \
	    "$(media_root)/adx/sh4/libADX.a" -o "$(media_root)/$@$(oix_suffix).elf"

.PHONY: kosenc kosenc-test kosenc-install
kosenc kosenc-test kosenc-install:
	$(MAKE) -C tools $@
