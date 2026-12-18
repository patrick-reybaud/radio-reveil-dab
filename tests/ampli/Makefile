# Essai de la commande de l'ampli (firmware/App/audio/amp.c).   make -C tests/ampli
ROOT := ../..
B := build
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -I$(ROOT)/firmware/App/audio

all: $(B)/test_ampli
	$(B)/test_ampli

$(B)/test_ampli: test_ampli.c $(ROOT)/firmware/App/audio/amp.c $(ROOT)/firmware/App/audio/amp.h | $(B)
	$(CC) $(CFLAGS) test_ampli.c $(ROOT)/firmware/App/audio/amp.c -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
