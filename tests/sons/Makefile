# Essai des sons de l'utilisateur : le vrai code de la radio (audio/sons.c : rangement en flash,
# réception, lecture MP3) face à la vraie logique du module (esp32/main/sonscat.c), par une liaison
# simulée et une flash externe simulée, pannes comprises.      make -C tests/sons      (V=1 : traces)
ROOT := ../..
B := build
APP := $(ROOT)/firmware/App
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wshadow -Wno-unused-parameter \
  -Istubs -I$(APP)/audio -I$(APP)/bt -I$(APP)/storage -I$(APP)/app -I$(ROOT)/esp32/main \
  -I$(ROOT)/firmware/Middlewares/Third_Party/minimp3
SRC := test_sons.c $(APP)/audio/sons.c $(APP)/audio/tones.c $(APP)/bt/resample.c $(ROOT)/esp32/main/sonscat.c

all: $(B)/test_sons
	$(B)/test_sons $(if $(V),-v)

$(B)/test_sons: $(SRC) $(APP)/audio/sons.h $(ROOT)/esp32/main/sonscat.h $(wildcard stubs/*.h) | $(B)
	$(CC) $(CFLAGS) $(SRC) -lm -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
