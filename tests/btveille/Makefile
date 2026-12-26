# Essai de la veille du modem : le vrai btlink.c face à un modem simulé, en temps simulé.
#   make -C tests/btveille
ROOT := ../..
B := build
CFLAGS := -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-parameter -Wno-deprecated-declarations \
  -Istubs -I$(ROOT)/firmware/App/bt -I$(ROOT)/firmware/App/replay -I$(ROOT)/firmware/App/audio

all: $(B)/test_veille
	$(B)/test_veille
	$(B)/test_veille 2147484648
	$(B)/test_veille 4294960000

$(B)/test_veille: test_veille.c $(ROOT)/firmware/App/bt/btlink.c $(wildcard stubs/*.h) | $(B)
	$(CC) $(CFLAGS) test_veille.c -lm -lpthread -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
