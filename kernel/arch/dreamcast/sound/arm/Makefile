all: stream.drv

.DELETE_ON_ERROR:
CHECK_LAYOUT = python3 $(KOS_BASE)/utils/aica-firmware-check/check.py --cc="$(DC_ARM_CC)" --flags="$(AICA_BASE_CFLAGS)" --size-objects="$(AICA_SIZE_OBJS)" --includes="$(DC_ARM_INCS)" $(FIRMWARE_C_OBJS)

aica_fw.h: stream.drv
	$(KOS_BASE)/utils/bin2c/bin2c stream.drv aica_fw.h.tmp
	echo 'unsigned char aica_fw[] = {' > aica_fw.h
	cat aica_fw.h.tmp >> aica_fw.h
	echo '};' >> aica_fw.h
	-rm aica_fw.h.tmp

ARM_CC_IS_AVAILABLE=0
ifdef DC_ARM_CC
  ifneq ("$(wildcard $(DC_ARM_CC))", "") 
    ARM_CC_IS_AVAILABLE=1
  endif
endif

ifeq ($(ARM_CC_IS_AVAILABLE), 1)
# Only compile this if we have an ARM compiler handy
stream.drv: prog.elf $(KOS_BASE)/utils/aica-firmware-check/check.py $(KOS_BASE)/utils/aica-firmware-check/helpers.json
	$(DC_ARM_OBJCOPY) -O binary $< $@
	@$(CHECK_LAYOUT) >/dev/null
else
# Otherwise use precompiled ARM binary
stream.drv: stream.drv.prebuilt
	cp $< $@
endif

# Keep the image, BSS and stack below the command queue at 64 KiB.
# Limit size optimization to the resident ARM driver.
# ARM GCC 8.5 emits RSBS/ADC zero tests at both optimization levels.
# Flycast 2.7 loses carry for 0 - 0. Avoid that peephole in firmware only.
AICA_BASE_CFLAGS = $(DC_ARM_CFLAGS) -fno-peephole2
AICA_CFLAGS = $(AICA_BASE_CFLAGS)
AICA_DEPFLAGS = -MMD -MP -MF $@.d -MT $@
AICA_SIZE_OBJS = $(filter-out $(ASQ_OBJS),$(FIRMWARE_C_OBJS))
ASQ_DIR = $(KOS_BASE)/utils/aica-sequence-tool/native
ASQ_OBJS = aica_sequence_resource.o aica_sequence.o aica_music_sequence.o asq_native.o asq_catalog.o asq_wire.o asq_live.o

MUSIC_OBJS = aica_music.o aica_music_bank.o aica_music_wire.o aica_music_live.o
FIRMWARE_C_OBJS = main.o aica.o aica_observer.o aica_bank_registry.o $(MUSIC_OBJS) $(ASQ_OBJS)

$(AICA_SIZE_OBJS): private AICA_CFLAGS := $(patsubst -O2,-Os,$(AICA_BASE_CFLAGS))

prog.elf: crt0.o $(FIRMWARE_C_OBJS)
	$(DC_ARM_CC) $(AICA_HELPERS) -Wl,-Ttext,0x00000000,-Map,prog.map,-N -nostartfiles -nostdlib -e reset -o prog.elf crt0.o $(FIRMWARE_C_OBJS) -lgcc

.PHONY: check-layout
check-layout: prog.elf stream.drv
	$(CHECK_LAYOUT)

.PHONY: check-layout-test
check-layout-test:
	python3 $(KOS_BASE)/tests/aica-firmware-check/test.py --cc="$(DC_ARM_CC)"

%.o: %.c
	$(DC_ARM_CC) $(AICA_CFLAGS) $(AICA_DEPFLAGS) $(DC_ARM_INCS) -I. -I$(ASQ_DIR) -I $(KOS_BASE)/kernel/arch/dreamcast/include -I $(KOS_BASE)/kernel/arch/dreamcast/include/dc/sound -c $< -o $@

%.o: %.s
	$(DC_ARM_AS) $(DC_ARM_AFLAGS) $< -o $@

clean:
	-rm -f *.o $(FIRMWARE_C_OBJS:%=%.d) *.srec *.elf 1ST_READ.BIN prog.bin *.bck prog.map stream.drv

main.o aica_observer.o: aica_observer.h $(KOS_BASE)/kernel/arch/dreamcast/include/dc/sound/aica_observation.h

main.o aica_observer.o: $(KOS_BASE)/kernel/arch/dreamcast/include/dc/sound/aica_completion.h
aica.o main.o: aica.h aica_cmd_iface.h
aica.o: aica_pitch.h
main.o: flycast_pcm16_cut.h flycast_pcm16_cut.inc
main.o aica_bank_registry.o: aica_bank_registry.h $(KOS_BASE)/kernel/arch/dreamcast/include/dc/sound/aica_bank_registry.h

main.o $(MUSIC_OBJS): aica_music_live.h aica_music.h aica_music_bank.h aica_music_wire.h aica_music_sequence.h

main.o aica_sequence_resource.o: aica_sequence_resource.h $(ASQ_DIR)/wire.h $(ASQ_DIR)/catalog.h $(ASQ_DIR)/asq.h
main.o aica_sequence_resource.o asq_live.o: $(ASQ_DIR)/live.h aica_music_sequence.h aica_music_wire.h
main.o $(ASQ_OBJS): aica_sequence.h $(ASQ_DIR)/asq.h
main.o aica_sequence_resource.o: $(KOS_BASE)/kernel/arch/dreamcast/include/dc/sound/aica_sequence_resource.h $(KOS_BASE)/kernel/arch/dreamcast/include/dc/sound/aica_music_live.h
asq_wire.o: $(ASQ_DIR)/asq.h aica_cmd_iface.h
asq_native.o: $(ASQ_DIR)/asq.c $(ASQ_DIR)/asq.h aica_sequence.h
	$(DC_ARM_CC) $(AICA_CFLAGS) $(AICA_DEPFLAGS) $(DC_ARM_INCS) -I. -I$(KOS_BASE)/kernel/arch/dreamcast/include -c $< -o $@
asq_catalog.o: $(ASQ_DIR)/catalog.c $(ASQ_DIR)/catalog.h $(ASQ_DIR)/asq.h
	$(DC_ARM_CC) $(AICA_CFLAGS) $(AICA_DEPFLAGS) $(DC_ARM_INCS) -I. -I$(KOS_BASE)/kernel/arch/dreamcast/include -c $< -o $@
asq_wire.o: $(ASQ_DIR)/wire.c $(ASQ_DIR)/wire.h $(ASQ_DIR)/catalog.h
	$(DC_ARM_CC) $(AICA_CFLAGS) $(AICA_DEPFLAGS) $(DC_ARM_INCS) -I. -I$(KOS_BASE)/kernel/arch/dreamcast/include -c $< -o $@
asq_live.o: $(ASQ_DIR)/live.c $(ASQ_DIR)/live.h $(ASQ_DIR)/catalog.h $(ASQ_DIR)/asq.h aica_music_sequence.h aica_music_wire.h
	$(DC_ARM_CC) $(AICA_CFLAGS) $(AICA_DEPFLAGS) $(DC_ARM_INCS) -I. -I$(KOS_BASE)/kernel/arch/dreamcast/include -c $< -o $@

# Every aggregate user must rebuild when private music state/callbacks change.
$(FIRMWARE_C_OBJS): Makefile aica_music.h aica_music_bank.h aica_music_live.h

-include $(FIRMWARE_C_OBJS:%=%.d)
