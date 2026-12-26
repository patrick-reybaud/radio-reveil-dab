# Essai du poste et de l'enceinte ensemble : retard du haut-parleur du poste et partage des voies
# (firmware/App/audio/duo.c).   make -C tests/duo
ROOT := ../..
B := build
A := $(ROOT)/firmware/App/audio
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wextra -Wshadow -I$(A)

all: $(B)/test_duo
	$(B)/test_duo

$(B)/test_duo: test_duo.c $(A)/duo.c $(A)/duo.h | $(B)
	$(CC) $(CFLAGS) test_duo.c $(A)/duo.c -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
