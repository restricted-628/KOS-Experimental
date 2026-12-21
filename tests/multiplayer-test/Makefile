include ../Makefile.host-test
include ../../utils/Makefile.host-lz4
MP = ../../addons/libMP
SOURCES = main.c $(MP)/players.c $(MP)/rollback.c $(MP)/checkpoint.c \
          $(MP)/wire.c $(MP)/replay.c $(MP)/replay_lz4.c $(LZ4_HOST_LIB)/lz4.c
CFLAGS += $(HOST_LZ4_WARNINGS)
HEADER = ../../addons/include/kos/multiplayer.h

.PHONY: test clean dreamcast
test: multiplayer-test
	./multiplayer-test

# Exercise discovery retries, packet loss and duplicate delivery on the host.
multiplayer-test: $(SOURCES) lan-test.o $(HEADER) $(MP)/lan_internal.h $(MP)/wire.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -DINJECT_LOSS $(SOURCES) lan-test.o -o $@

lan-test.o: $(MP)/lan.c $(HEADER) $(MP)/lan_internal.h $(MP)/wire.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -Dsendto=test_sendto -c $< -o $@

dreamcast:
	kos-cc -Wall -Wextra -Werror main.c -lMP -lLZ4 -o multiplayer.elf

clean:
	rm -f multiplayer-test lan-test.o multiplayer.elf
