# Include after Makefile.rules and before the target's prerequisites.
# The resident clients are built for this application with the matching SDK.
aica_bank_dir := $(KOS_BASE)/utils/aica-bank-tool/native
aica_music_dir := $(KOS_BASE)/utils/aica-music-client
aica_sequence_dir := $(KOS_BASE)/utils/aica-sequence-tool/native
aica_arm_dir := $(KOS_BASE)/kernel/arch/dreamcast/sound/arm
aica_dirs := $(KOS_BASE)/utils/aica $(aica_bank_dir) $(aica_music_dir) $(aica_sequence_dir) $(aica_arm_dir)
KOS_CFLAGS += $(addprefix -I,$(aica_dirs)) -I$(aica_arm_dir)/..
AICA_MUSIC_OBJS := $(addprefix aica-client-,abk.o abk_upload.o abk_registry.o \
    music_client.o music_live.o live-owner.o live-client.o owner.o client.o asq.o aica_sequence.o)

aica-client-abk.o: $(aica_bank_dir)/abk.c
	kos-cc $(KOS_CFLAGS) -MMD -c $< -o $@
aica-client-abk%.o: $(aica_bank_dir)/abk%.c
	kos-cc $(KOS_CFLAGS) -MMD -c $< -o $@
aica-client-music_%.o: $(aica_music_dir)/music_%.c
	kos-cc $(KOS_CFLAGS) -MMD -c $< -o $@
aica-client-aica_sequence.o: $(aica_arm_dir)/aica_sequence.c
	kos-cc $(KOS_CFLAGS) -MMD -c $< -o $@
aica-client-%.o: $(aica_sequence_dir)/%.c
	kos-cc $(KOS_CFLAGS) -MMD -c $< -o $@

-include $(AICA_MUSIC_OBJS:.o=.d)
