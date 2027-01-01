# KallistiOS ##version##
#
# libmp3/Makefile
# (c)2001 Megan Potter
# (c)2023 Ruslan Rostovtsev
#

OBJS = snd_iface.o \
	snd_adx.o \
	snd_adx_pipe.o \
	snd_adx_input.o \
	snd_dsp.o \
	snd_dsp_program.o \
	snd_sfxmgr.o \
	snd_channel.o \
	snd_port.o \
	snd_observation.o \
	snd_playback.o \
	snd_stream.o \
	snd_stream_service.o \
	snd_mem.o \
	snd_pcm_split.o \
	snd_pcm16_sq.o

ifneq ($(KOS_SUBARCH), naomi)
    OBJS += snd_gdstream.o
    # Ordinary and banked players share one driver and one stream lifetime.
    snd_gdstream.o: CPPFLAGS += -DKOS_GDSTREAM_FINITE
endif

KOS_CFLAGS += -I $(KOS_BASE)/kernel/arch/dreamcast/include/dc/sound

ifeq ($(strip $(AICA_FIRMWARE)),)
SUBDIRS = arm
AICA_IMAGE = arm/stream.drv
else
AICA_IMAGE = $(AICA_FIRMWARE)
endif

include $(KOS_BASE)/Makefile.prefab

# The recursive build may replace this file. A recipe makes make re-read its
# timestamp after subdirs, so the embedding cannot retain the previous image.
arm/stream.drv: subdirs
	@test -f $@

snd_iface.o: snd_stream_drv.c arm/aica_cmd_iface.h snd_iface_internal.h
snd_dsp.o: snd_iface_internal.h
snd_dsp.o snd_dsp_program.o: ../include/dc/sound/dsp.h

snd_stream.o: snd_flycast_pcm16_pause.h snd_flycast_pcm16_pause.inc \
	snd_pcm16_restart.h snd_pcm16_restart.inc snd_pcm16_park.inc \
	snd_flycast_pcm16_restart.h snd_flycast_pcm16_restart.inc \
	arm/aica_pitch.h arm/flycast_pcm16_cut.h

# Re-evaluate the selection even when switching to an older image.
.PHONY: check-aica-image
snd_stream_drv.c: $(AICA_IMAGE) $(KOS_BASE)/utils/bin2c/bin2c check-aica-image
	@test -s "$<" && test "$$(wc -c < "$<")" -le 65536 && test $$(( $$(wc -c < "$<") % 4 )) -eq 0
	@$(KOS_BASE)/utils/bin2c/bin2c "$<" $@.tmp snd_stream_drv
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv $@.tmp $@; fi

clean:
	-rm -f snd_stream_drv.c
