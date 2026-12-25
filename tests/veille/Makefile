# Essai de la veille de la radio : le vrai power.c, matériel simulé.   make -C tests/veille   (V=1 : traces)
ROOT := ../..
B := build
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-parameter \
  -Istubs -I$(ROOT)/firmware/App/power -I$(ROOT)/firmware/App/bt -I$(ROOT)/firmware/App/storage -I$(ROOT)/firmware/App/clock -I$(ROOT)/firmware/App/app -I$(ROOT)/firmware/App/audio

all: $(B)/test_veille
	$(B)/test_veille $(if $(V),-v)

$(B)/test_veille: test_veille.c $(ROOT)/firmware/App/power/power.c $(wildcard stubs/*.h) | $(B)
	$(CC) $(CFLAGS) test_veille.c $(ROOT)/firmware/App/power/power.c -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
