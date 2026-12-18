# Essai de l'égaliseur du haut-parleur (firmware/App/audio/eq.c).   make -C tests/egaliseur
ROOT := ../..
B := build
A := $(ROOT)/firmware/App/audio
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -I$(A)

all: $(B)/test_eq
	$(B)/test_eq

$(B)/test_eq: test_eq.c $(A)/eq.c $(A)/eq.h $(A)/eq_presets.h | $(B)
	$(CC) $(CFLAGS) test_eq.c $(A)/eq.c -lm -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
