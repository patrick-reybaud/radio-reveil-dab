# Essai du poste et de l'enceinte ensemble : retard du haut-parleur du poste et partage des voies
# (firmware/App/audio/duo.c).   make -C tests/duo
ROOT := ../..
B := build
A := $(ROOT)/firmware/App/audio
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wextra -Wshadow -I$(A)

all: $(B)/test_duo $(B)/test_bips $(B)/test_profils $(B)/test_duoctl $(B)/test_sortie
	$(B)/test_duo
	$(B)/test_bips $(B)
	$(B)/test_profils
	$(B)/test_duoctl
	$(B)/test_sortie

$(B)/test_duo: test_duo.c $(A)/duo.c $(A)/duo.h | $(B)
	$(CC) $(CFLAGS) test_duo.c $(A)/duo.c -o $@

# Bips de mesure : le banc écrit aussi un cycle de chaque voie dans $(B)/bips_poste.wav et bips_enceinte.wav
$(B)/test_bips: test_bips.c $(A)/bips.c $(A)/bips.h | $(B)
	$(CC) $(CFLAGS) test_bips.c $(A)/bips.c -lm -o $@

# Profils des enceintes, stockage tenu en mémoire
ST := $(ROOT)/firmware/App/storage
$(B)/test_profils: test_profils.c $(ST)/spkprof.c $(ST)/spkprof.h | $(B)
	$(CC) $(CFLAGS) -I$(ST) test_profils.c $(ST)/spkprof.c -o $@

# Profil de l'enceinte reliée, messages de la page de mesure, bips : le vrai duoctl.c et le vrai
# spkprof.c ; sortie audio, liaison et stockage simulés
F := $(ROOT)/firmware/App
$(B)/test_duoctl: test_duoctl.c $(F)/bt/duoctl.c $(F)/bt/duoctl.h $(ST)/spkprof.c $(A)/duo.c | $(B)
	$(CC) $(CFLAGS) -I../btduo/stubs_radio -I$(ST) -I$(F)/bt -I$(F)/app -I$(F)/drivers test_duoctl.c $(F)/bt/duoctl.c \
	  $(ST)/spkprof.c $(A)/duo.c -lm -o $@

# La vraie sortie audio, avec des bouchons à la place de la carte : bips et volumes par côté
$(B)/test_sortie: test_sortie.c $(A)/audio_out.c $(A)/audio_out.h $(A)/amp.c $(A)/duo.c $(A)/bips.c $(wildcard stubs_sortie/*.h) | $(B)
	$(CC) $(CFLAGS) -Wno-unused-function -Wno-unused-parameter -Istubs_sortie -I$(F)/drivers test_sortie.c $(A)/amp.c $(A)/duo.c \
	  $(A)/bips.c -lm -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
