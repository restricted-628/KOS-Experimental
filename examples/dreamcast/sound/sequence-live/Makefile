TARGET = sequence-live.elf
all: $(TARGET)
include $(KOS_BASE)/Makefile.rules
include $(KOS_BASE)/utils/aica/music.mk

OBJS = main.o $(AICA_MUSIC_OBJS)
bank.h: make-bank.py $(KOS_BASE)/utils/aica-bank-tool/aica_bank.py $(KOS_BASE)/utils/aica-bank-tool/fixture.py
	python3 make-bank.py
score.h: make-score.py $(KOS_BASE)/utils/aica-sequence-tool/asq.py
	python3 make-score.py
main.o: main.c bank.h score.h $(aica_bank_dir)/abk.h $(KOS_BASE)/utils/aica/music.mk
	kos-cc $(KOS_CFLAGS) -MMD -c $< -o $@
-include main.d
$(TARGET): $(OBJS) $(KOS_BASE)/lib/$(KOS_ARCH)/libkallisti.a
	kos-cc -Wl,-Map,sequence-live.map -o $@ $(OBJS)
clean:
	-rm -f $(TARGET) $(OBJS) $(OBJS:.o=.d) bank.h score.h sequence-live.map
run: $(TARGET)
	$(KOS_LOADER) $(TARGET)
