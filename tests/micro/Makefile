# Mesure du retard de l'enceinte par les micros du module (esp32/main/ecoute.c), avec les vrais balayages
# de la radio (firmware/App/audio/bips.c).   make -C tests/micro
ROOT := ../..
B := build
A := $(ROOT)/firmware/App/audio
E := $(ROOT)/esp32/main
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wextra -Wshadow -I$(A) -I$(E)

all: $(B)/test_ecoute
	$(B)/test_ecoute $(B)

# Le banc écrit aussi la scène ordinaire, telle que le micro l'entend, dans $(B)/ecoute.wav
$(B)/test_ecoute: test_ecoute.c $(E)/ecoute.c $(E)/ecoute.h $(A)/bips.c $(A)/bips.h | $(B)
	$(CC) $(CFLAGS) test_ecoute.c $(E)/ecoute.c $(A)/bips.c -lm -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
