# Télécommande par la page du module, côté radio (firmware/App/bt/telctl.c) : les ordres et l'état, face à
# une radio simulée.   make -C tests/tel
ROOT := ../..
B := build
F := $(ROOT)/firmware/App
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wextra -Wshadow \
  -I../btduo/stubs_radio -I$(F)/bt -I$(F)/app -I$(F)/radio -I$(F)/replay -I$(F)/storage -I$(F)/audio -I$(F)/drivers -I$(F)/clock

M := $(ROOT)/esp32/main

all: $(B)/test_tel $(B)/test_tele
	$(B)/test_tel
	rm -rf $(B)/docs && mkdir -p $(B)/docs
	$(B)/test_tele $(B)/docs; a=$$?; python3 verifier.py $(B)/docs; b=$$?; [ $$a = 0 ] && [ $$b = 0 ]

# Côté module : état gardé et rendu en JSON à la page (esp32/main/tele.c), relu par un vrai lecteur JSON
$(B)/test_tele: test_tele.c $(M)/tele.c $(M)/tele.h $(M)/bugcat.c | $(B)
	$(CC) -std=gnu11 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wextra -Wshadow -I$(M) \
	  -I$(F)/bt -I$(F)/storage -I../wifi/stubs test_tele.c $(M)/tele.c $(M)/bugcat.c -o $@

$(B)/test_tel: test_tel.c $(F)/bt/telctl.c $(F)/bt/telctl.h | $(B)
	$(CC) $(CFLAGS) test_tel.c $(F)/bt/telctl.c -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
