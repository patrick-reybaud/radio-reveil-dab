# Essai du choix de la vitesse du processeur (firmware/App/power/cpugov.c).   make -C tests/horloge
ROOT := ../..
B := build
P := $(ROOT)/firmware/App/power
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -I$(P)

all: $(B)/test_horloge
	$(B)/test_horloge

$(B)/test_horloge: test_horloge.c $(P)/cpugov.c $(P)/cpugov.h | $(B)
	$(CC) $(CFLAGS) test_horloge.c $(P)/cpugov.c -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
