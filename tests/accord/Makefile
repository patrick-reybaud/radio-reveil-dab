# Essai de l'accord du récepteur DAB (firmware/App/radio/accord.c) face à un récepteur simulé.
#   make -C tests/accord
ROOT := ../..
B := build
A := $(ROOT)/firmware/App
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -I$(A)/radio -I$(A)/app

all: $(B)/test_accord
	$(B)/test_accord

$(B)/test_accord: test_accord.c $(A)/radio/accord.c $(A)/radio/accord.h $(A)/radio/c100.h | $(B)
	$(CC) $(CFLAGS) test_accord.c $(A)/radio/accord.c -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
