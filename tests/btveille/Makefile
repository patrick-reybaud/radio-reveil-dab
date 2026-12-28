# Essai de la veille du modem : le vrai btlink.c face à un modem simulé, en temps simulé.
#   make -C tests/btveille
#   make -C tests/btveille avant    la liaison de la radio 0.19.2 (commit 6f2bc2c) : le scénario 9 y échoue
ROOT := ../..
B := build
AVANT := 6f2bc2c
CFLAGS := -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-parameter -Wno-deprecated-declarations \
  -Istubs -I$(ROOT)/firmware/App/bt -I$(ROOT)/firmware/App/replay -I$(ROOT)/firmware/App/audio

all: $(B)/test_veille $(B)/test_son
	$(B)/test_veille
	$(B)/test_veille 2147484648
	$(B)/test_veille 4294960000
	$(B)/test_son

# La vraie liaison et la vraie conversion du son de l'enceinte ensemble (btlink.c et btspk.c), face au modem
# simulé : blocages de la liaison Bluetooth, son suspendu puis repris
BT := $(ROOT)/firmware/App/bt
SON = $(CC) -O1 -g -Wall -I../btspk/stubs -I$(BT) -DBTSPK_SDRAM= -c $(BT)/btspk.c -o $(B)/btspk_son.o && \
  $(CC) $(CFLAGS) -DVRAI_BTSPK
$(B)/test_son: test_veille.c $(BT)/btlink.c $(BT)/btspk.c $(wildcard stubs/*.h) | $(B)
	$(SON) test_veille.c $(B)/btspk_son.o -lm -lpthread -o $@

$(B)/test_veille: test_veille.c $(ROOT)/firmware/App/bt/btlink.c $(wildcard stubs/*.h) | $(B)
	$(CC) $(CFLAGS) test_veille.c -lm -lpthread -o $@

avant: $(B)/test_avant $(B)/test_son_avant
	-$(B)/test_avant
	-$(B)/test_son_avant

$(B)/test_avant: test_veille.c $(wildcard stubs/*.h) | $(B)
	git -C $(ROOT) show $(AVANT):firmware/App/bt/btlink.c > $(B)/btlink_avant.c
	$(CC) $(CFLAGS) -I. -DBTLINK_C='"$(abspath $(B))/btlink_avant.c"' test_veille.c -lm -lpthread -o $@

$(B)/test_son_avant: test_veille.c $(BT)/btspk.c $(wildcard stubs/*.h) | $(B)
	git -C $(ROOT) show $(AVANT):firmware/App/bt/btlink.c > $(B)/btlink_avant.c
	$(SON) -I. -DBTLINK_C='"$(abspath $(B))/btlink_avant.c"' test_veille.c $(B)/btspk_son.o -lm -lpthread -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all avant clean
