ROOT = ../../addons
CFLAGS ?= -std=gnu17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined
CPPFLAGS += -I$(ROOT)/include -I$(ROOT)/libconio/include -I$(ROOT)/libkosh/include
SRCS = test.c $(ROOT)/libconio/edit.c $(ROOT)/libkosh/command.c \
       $(ROOT)/libkosh/console.c $(ROOT)/libKUI/kui.c $(ROOT)/libKUI/draw.c $(ROOT)/libKUI/dialog.c

.PHONY: test clean
test:
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SRCS) -o console-ui-test
	./console-ui-test

clean:
	$(RM) console-ui-test
	$(RM) -r console-ui-test.dSYM
