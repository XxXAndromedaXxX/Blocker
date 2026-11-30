PS5_PAYLOAD_SDK ?=
ifeq ($(strip $(PS5_PAYLOAD_SDK)),)
$(error PS5_PAYLOAD_SDK is not set; point it at the installed PS5 payload SDK)
endif

include $(PS5_PAYLOAD_SDK)/toolchain/prospero.mk

ELF := notification_blocker.elf
CFLAGS := -O2 -Wall -Wextra -Werror

.PHONY: all clean
all: $(ELF)

$(ELF): main.c
	$(CC) $(CFLAGS) -o $@ $<

clean:
	rm -f $(ELF)
