# Essai du tampon du son du téléphone (firmware/App/bt/btaudio.c) : son avance s'allonge quand le Bluetooth a
# des trous, revient quand il n'en a plus, et le retard ne grandit pas après une rafale.
#   make -C tests/btaudio
ROOT := ../..
B := build
A := $(ROOT)/firmware/App/bt
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wextra -Istubs -I../btspk/stubs -I$(A)

all: $(B)/test_btaudio
	$(B)/test_btaudio

$(B)/test_btaudio: test_btaudio.c $(A)/btaudio.c $(A)/btaudio.h $(A)/resample.c $(wildcard stubs/*.h) | $(B)
	$(CC) $(CFLAGS) test_btaudio.c $(A)/resample.c -lm -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
