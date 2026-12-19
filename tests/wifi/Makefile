# Essai du réglage du Wi-Fi sur le poste : le vrai code de la radio (wifictl.c) face au vrai
# assemblage du modem (wcfg.c), par une liaison simulée qui perd des messages.
#   make -C tests/wifi
ROOT := ../..
B := build
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wshadow \
  -Istubs -I$(ROOT)/firmware/App/bt -I$(ROOT)/esp32/main

all: $(B)/test_wifi
	$(B)/test_wifi

$(B)/test_wifi: test_wifi.c $(ROOT)/firmware/App/bt/wifictl.c $(ROOT)/esp32/main/wcfg.c \
  $(ROOT)/firmware/App/bt/wifictl.h $(ROOT)/esp32/main/wcfg.h $(wildcard stubs/*.h) | $(B)
	$(CC) $(CFLAGS) test_wifi.c $(ROOT)/firmware/App/bt/wifictl.c $(ROOT)/esp32/main/wcfg.c -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
