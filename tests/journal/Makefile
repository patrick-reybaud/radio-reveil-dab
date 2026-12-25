# Essai du journal du poste : le vrai code de la radio (storage/journal.c : tampon, rangement en
# flash ; bt/jrnlink.c : passage par la liaison) face à la vraie logique du module (esp32/main/jrncat.c),
# par une liaison simulée qui perd des paquets et une flash externe simulée que l'on peut couper au
# milieu d'une écriture.      make -C tests/journal      (V=1 : traces)
ROOT := ../..
B := build
APP := $(ROOT)/firmware/App
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wshadow -Wno-unused-parameter \
  -DJOURNAL_BANC -Istubs -I$(APP)/storage -I$(APP)/bt -I$(APP)/app -I$(APP)/clock -I$(ROOT)/esp32/main
SRC := test_journal.c $(APP)/storage/journal.c $(APP)/bt/jrnlink.c $(ROOT)/esp32/main/jrncat.c
DEP := $(APP)/storage/journal.h $(APP)/bt/jrnlink.h $(APP)/bt/btlink_flux.h $(APP)/bt/btlink_proto.h \
  $(ROOT)/esp32/main/jrncat.h $(wildcard stubs/*.h)

all: $(B)/test_journal
	$(B)/test_journal $(if $(V),-v)

$(B)/test_journal: $(SRC) $(DEP) | $(B)
	$(CC) $(CFLAGS) $(SRC) -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
