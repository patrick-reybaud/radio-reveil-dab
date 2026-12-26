# Essai de l'accord du récepteur DAB (firmware/App/radio/accord.c) face à un récepteur simulé.
#   make -C tests/accord
ROOT := ../..
B := build
A := $(ROOT)/firmware/App
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -I$(A)/radio -I$(A)/app

all: $(B)/test_accord $(B)/test_relance $(B)/test_heure
	$(B)/test_accord
	$(B)/test_relance
	$(B)/test_heure

# La relance d'un récepteur absent : la vraie fonction, extraite de radio.c
$(B)/relance.inc: $(A)/radio/radio.c | $(B)
	sed -n '/^static volatile bool stop_asked;/,/^static void dongle_off/p' $< | sed '$$d' > $@
	grep -q '^static bool dongle_on' $@

$(B)/test_relance: test_relance.c $(B)/relance.inc | $(B)
	$(CC) $(CFLAGS) -I$(B) test_relance.c -o $@

# La remise à l'heure de nuit : de même
$(B)/heure.inc: $(A)/radio/radio.c | $(B)
	sed -n '/^static bool sync_idle/,/^static void radio_task/p' $< | sed '$$d' > $@
	grep -q '^static void do_time_sync' $@

$(B)/test_heure: test_heure.c $(B)/heure.inc $(A)/radio/accord.c $(A)/radio/accord.h | $(B)
	$(CC) $(CFLAGS) -I$(B) test_heure.c $(A)/radio/accord.c -o $@

$(B)/test_accord: test_accord.c $(A)/radio/accord.c $(A)/radio/accord.h $(A)/radio/c100.h | $(B)
	$(CC) $(CFLAGS) test_accord.c $(A)/radio/accord.c -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
