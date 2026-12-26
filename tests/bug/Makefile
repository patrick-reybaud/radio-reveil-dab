# Essai de la déclaration d'un bug sur le poste : le vrai code de la radio (bugctl.c) face à la vraie
# logique du module (esp32/main/bugcat.c), par une liaison simulée qui perd des messages, et un journal
# simulé lu par morceaux. Les tickets produits sont relus par verifier.py comme GitHub les lirait.
#   make -C tests/bug
ROOT := ../..
B := build
APP := $(ROOT)/firmware/App
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wshadow -Wno-unused-parameter \
  -I../wifi/stubs -I$(APP)/bt -I$(APP)/storage -I$(APP)/drivers -I$(ROOT)/esp32/main
SRC := test_bug.c $(APP)/bt/bugctl.c $(ROOT)/esp32/main/bugcat.c
DEP := $(APP)/bt/bugctl.h $(ROOT)/esp32/main/bugcat.h $(ROOT)/esp32/main/jrncat.h $(APP)/bt/btlink_proto.h \
  $(wildcard ../wifi/stubs/*.h)

all: $(B)/test_bug
	rm -rf $(B)/docs && mkdir -p $(B)/docs
	$(B)/test_bug $(B)/docs; a=$$?; python3 verifier.py $(B)/docs; b=$$?; [ $$a = 0 ] && [ $$b = 0 ]

$(B)/test_bug: $(SRC) $(DEP) | $(B)
	$(CC) $(CFLAGS) $(SRC) -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
