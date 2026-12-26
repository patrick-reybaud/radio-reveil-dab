# Essais de la conversion 48 → 44,1 kHz vers l'enceinte Bluetooth (firmware/App/bt/btspk.c).
#   make -C tests/btspk
# test_btspk : fréquence et pureté du son converti, correction qui suit la dérive (cinq minutes de
# son par cas : c'est long). test_retard : le retard total tient, module avec son anneau d'avance.
ROOT := ../..
B := build
A := $(ROOT)/firmware/App/bt
CFLAGS := -O2 -g -Wall -Wextra -Istubs -I$(A) -DBTSPK_SDRAM=

all: $(B)/test_retard $(B)/test_btspk
	$(B)/test_retard
	$(B)/test_btspk

$(B)/%: %.c $(A)/btspk.c $(A)/btspk.h $(wildcard stubs/*.h) | $(B)
	$(CC) $(CFLAGS) $< $(A)/btspk.c -lm -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
