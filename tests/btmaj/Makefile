# Essai de la mise à jour de la radio : les vrais boot.c et fwupdate.c, flashs simulées, coupures de
# courant comprises.      make -C tests/btmaj      (V=1 pour les traces)
ROOT := ../..
B := build
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-parameter -Wno-unused-function \
  -Istubs -I$(ROOT)/firmware/App/bt -I$(ROOT)/firmware/App/storage

all: $(B)/test_maj
	$(B)/test_maj $(if $(V),-v)

$(B)/test_maj: test_maj.c boot_host.c fwupdate_host.c host.h $(ROOT)/firmware/boot/boot.c \
  $(wildcard $(ROOT)/firmware/App/bt/fw*.[ch]) $(wildcard $(ROOT)/firmware/App/storage/extflash.[ch]) \
  $(wildcard stubs/*.h) | $(B)
	$(CC) $(CFLAGS) test_maj.c boot_host.c fwupdate_host.c -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
