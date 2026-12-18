# Essai de la mise en sommeil du circuit Ethernet (firmware/App/power/ethphy.c), face à un
# LAN8742A simulé au bout du bus de gestion.   make -C tests/ethernet   (V=1 : traces)
ROOT := ../..
B := build
P := $(ROOT)/firmware/App/power
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Istubs -I$(P)

all: $(B)/test_eth
	$(B)/test_eth $(if $(V),-v)

$(B)/test_eth: test_eth.c $(P)/ethphy.c $(P)/ethphy.h $(wildcard stubs/*.h) | $(B)
	$(CC) $(CFLAGS) test_eth.c $(P)/ethphy.c -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
