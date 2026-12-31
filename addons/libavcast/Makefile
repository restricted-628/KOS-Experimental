# Optional stand-alone comparison player. KOSdec never links this target.
.DEFAULT_GOAL := player
BUILD ?= .build
include $(KOS_BASE)/addons/libhacc/hacc.mk
SOURCES := player/dcv_player.c player/dcv_hud.c player/dcv_vmu.c player/dcv_vmu_lcd.c \
    mpeg2/sh4der_mpeg2_dec.c mpeg2/sh4der_mpeg2_ring.c mpeg2/sh4der_mpeg2_pvr.c \
    codecs/dcv_codec.c codecs/video/dcv_vcodec_mpeg1.c codecs/video/dcv_vcodec_mpeg2.c \
    codecs/video/dcv_vcodec_vq.c codecs/audio/dcv_acodec_wav.c media/dcv_mpegps.c audio/dcv_audio.c
OBJECTS := $(addprefix $(BUILD)/,$(SOURCES:.c=.o)) $(BUILD)/mpeg2/sh4_mpeg2_asm.o
FLAGS := -O3 -ffast-math -ffp-contract=fast -DDCV_ENABLE_VCODEC_MP4=0 \
    -DDCV_ENABLE_ACODEC_MP2=0 -DDCV_ENABLE_ACODEC_AAC=0 -DDCV_ENABLE_VCODEC_VQ=1 \
    -Iupstream/include -Iupstream/src/mpeg2 -Iaudio-lab/src/effects
.PHONY: player
player: $(BUILD)/avcast.elf
$(BUILD)/avcast.elf: $(OBJECTS)
	kos-cc $^ -lm -o $@
$(BUILD)/%.o: upstream/src/%.c Makefile
	@mkdir -p $(@D)
	kos-cc $(FLAGS) $(HACC_CPPFLAGS) -std=gnu17 -MD -MP -c $< -o $@
$(BUILD)/%.o: upstream/src/%.S Makefile
	@mkdir -p $(@D)
	kos-cc -c $< -o $@
-include $(OBJECTS:.o=.d)
