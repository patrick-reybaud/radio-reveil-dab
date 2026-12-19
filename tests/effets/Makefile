# Essais des effets sur la radio.   make -C tests/effets
#   test_fx     le moteur (firmware/App/audio/fx.c), nourri comme le fait la tâche audio
#   test_tache  la tâche audio elle-même : son texte est extrait de firmware/App/radio/radio.c et
#               tourne contre les vrais fx.c et timeshift.c, avec horloge, interruption de sortie,
#               tâche radio et écran simulés
#   make -C tests/effets ecoute   écrit build/*.wav : un extrait par effet, à écouter sur le Mac
ROOT := ../..
B := build
A := $(ROOT)/firmware/App/audio
R := $(ROOT)/firmware/App/radio
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -I$(A)

all: $(B)/test_fx $(B)/test_tache
	$(B)/test_fx
	$(B)/test_tache

ecoute: $(B)/test_fx
	$(B)/test_fx --wav $(B)

$(B)/test_fx: test_fx.c $(A)/fx.c $(A)/fx.h | $(B)
	$(CC) $(CFLAGS) test_fx.c $(A)/fx.c -lm -o $@

# Du décodage d'une unité à la fin de audio_task : tout ce qui suit le commentaire « Effets (fx.h) :
# tampon de sortie court », jusqu'à la section « API »
$(B)/tache_audio.inc: $(R)/radio.c | $(B)
	sed -n '/^\/\* Effets (fx.h) : tampon de sortie court/,/^\/\* API /p' $< > $@
	grep -q '^static void audio_task' $@

# timeshift.c place ses tableaux en SDRAM par un attribut de section, sans objet sur le Mac
$(B)/timeshift.o: $(A)/timeshift.c $(A)/timeshift.h | $(B)
	$(CC) $(CFLAGS) -Istubs -D'__attribute__(x)=' -c $< -o $@

$(B)/test_tache: test_tache.c $(B)/tache_audio.inc $(B)/timeshift.o $(A)/fx.c $(A)/fx.h | $(B)
	$(CC) $(CFLAGS) -Wno-unused-function -Wno-unused-variable -Wno-sign-compare -Istubs -I$(B) test_tache.c $(A)/fx.c $(B)/timeshift.o -lm -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all ecoute clean
