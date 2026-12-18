# Essai de la mise en veille du codec de l'Audio Kit (esp32/main/board.c), face à un codec simulé
# au bout du bus I2C.   make -C tests/codec
ROOT := ../..
B := build
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Istubs -I$(ROOT)/esp32/main

all: $(B)/test_codec
	$(B)/test_codec $(if $(V),-v)

$(B)/test_codec: test_codec.c $(ROOT)/esp32/main/board.c $(ROOT)/esp32/main/board.h $(wildcard stubs/*.h stubs/driver/*.h) | $(B)
	$(CC) $(CFLAGS) test_codec.c $(ROOT)/esp32/main/board.c -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
