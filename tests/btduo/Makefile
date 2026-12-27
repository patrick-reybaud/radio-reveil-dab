# Banc « téléphone et enceinte ensemble » : le vrai bt.c du module et les vraies couches A2DP,
# AVDTP et AVRCP de BTstack, face à des appareils simulés (voir banc.c).
#
#   make -C tests/btduo           le code du dépôt : tous les scénarios doivent passer
#   make -C tests/btduo avant     le module 0.11.0 (commit 31400d5), pour voir ce qui cassait
#   build/apres/banc -v jumelle   un scénario, avec les traces de bt.c (BANC_PILE=1 : celles de BTstack)
#
# BTstack est pris là où le module le prend : ~/esp/btstack, ou BTSTACK_ROOT (esp32/README.md).
ROOT := ../..
B := build
BTSTACK_ROOT ?= $(HOME)/esp/btstack
S := $(BTSTACK_ROOT)/src
AVANT := 31400d5

PILE := $(S)/classic/a2dp.c $(S)/classic/a2dp_sink.c $(S)/classic/a2dp_source.c \
  $(S)/classic/avdtp_initiator.c $(S)/classic/avdtp_sink.c $(S)/classic/avdtp_source.c $(S)/classic/avdtp_util.c \
  $(S)/classic/avrcp.c $(S)/classic/avrcp_controller.c $(S)/classic/avrcp_target.c $(S)/classic/avrcp_media_item_iterator.c \
  $(S)/classic/sdp_util.c $(S)/btstack_util.c $(S)/btstack_linked_list.c $(S)/btstack_memory.c $(S)/btstack_memory_pool.c
# Une division par zéro arrête le module, mais pas un Mac : elle arrête donc le banc
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined -fsanitize=integer-divide-by-zero \
  -fno-sanitize-recover=integer-divide-by-zero -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare \
  -Istubs -I$(ROOT)/esp32/main -I$(ROOT)/firmware/App/bt -I$(S) -I$(BTSTACK_ROOT)/platform/embedded \
  -I$(BTSTACK_ROOT)/3rd-party/bluedroid/encoder/include -I$(BTSTACK_ROOT)/3rd-party/bluedroid/decoder/include \
  -I$(BTSTACK_ROOT)/3rd-party/yxml -I$(BTSTACK_ROOT)/3rd-party/md5 -I$(BTSTACK_ROOT)/3rd-party/micro-ecc

# Sur le module, l'éditeur de liens détourne les deux fonctions de l'accepteur AVDTP vers
# avdtp_garde.c (option --wrap, esp32/main/CMakeLists.txt). Celui de macOS n'a pas cette option :
# le même détournement est fait ici en renommant les fonctions à la compilation.
F := avdtp_acceptor_stream_config_subsm
VERS_GARDE := -D$(F)=__wrap_$(F) -D$(F)_run=__wrap_$(F)_run
VERS_PILE := -D$(F)=__real_$(F) -D$(F)_run=__real_$(F)_run

all: $(B)/apres/banc $(B)/test_btctl $(B)/test_sbc
	$(B)/test_sbc
	$(B)/apres/banc
	$(B)/test_btctl

# Longueur des trames envoyées à l'enceinte, face au vrai encodeur
BLUEDROID := $(BTSTACK_ROOT)/3rd-party/bluedroid
$(B)/test_sbc: test_sbc.c $(ROOT)/esp32/main/sbclen.h | $(B)/apres
	$(CC) -std=gnu11 -O1 -w -Istubs -I$(ROOT)/esp32/main -I$(S) -I$(BTSTACK_ROOT)/platform/embedded -I$(BLUEDROID)/encoder/include \
	  -I$(BLUEDROID)/decoder/include test_sbc.c $(S)/classic/btstack_sbc_bluedroid.c \
	  $(wildcard $(S)/classic/btstack_sbc_common.c) $(wildcard $(S)/classic/btstack_sbc.c) $(S)/classic/btstack_sbc_plc.c \
	  $(S)/btstack_util.c \
	  $(wildcard $(BLUEDROID)/encoder/srce/*.c) $(wildcard $(BLUEDROID)/decoder/srce/*.c) -o $@

# Côté radio : ce que btctl.c comprend des événements de l'enceinte, cause de l'échec comprise
A := $(ROOT)/firmware/App
$(B)/test_btctl: test_btctl.c $(A)/bt/btctl.c $(A)/bt/btctl.h $(A)/bt/duoctl.c $(A)/storage/spkprof.c $(A)/audio/duo.c \
    $(A)/audio/duo.h $(wildcard stubs_radio/*.h) | $(B)/apres
	$(CC) -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Istubs_radio -I$(A)/bt -I$(A)/app -I$(A)/storage \
	  -I$(A)/replay -I$(A)/audio -I$(A)/drivers -I$(A)/radio -I$(A)/clock test_btctl.c $(A)/bt/btctl.c $(A)/bt/duoctl.c \
	  $(A)/storage/spkprof.c $(A)/audio/duo.c -lm -o $@

avant: $(B)/avant/banc
	-$(B)/avant/banc

$(B)/apres/banc: banc.c $(ROOT)/esp32/main/bt.c $(ROOT)/esp32/main/avdtp_garde.c $(wildcard stubs/*.h stubs/freertos/*.h) | $(B)/apres
	$(CC) $(CFLAGS) $(VERS_GARDE) -c $(S)/classic/avdtp.c -o $(B)/apres/avdtp.o
	$(CC) $(CFLAGS) $(VERS_PILE) -c $(S)/classic/avdtp_acceptor.c -o $(B)/apres/avdtp_acceptor.o
	$(CC) $(CFLAGS) banc.c $(ROOT)/esp32/main/bt.c $(ROOT)/esp32/main/avdtp_garde.c $(PILE) \
	  $(B)/apres/avdtp.o $(B)/apres/avdtp_acceptor.o -o $@

$(B)/avant/banc: banc.c $(wildcard stubs/*.h stubs/freertos/*.h) | $(B)/avant
	git -C $(ROOT) show $(AVANT):esp32/main/bt.c > $(B)/avant/bt.c
	echo 'int bt_speaker_volume(void) { return -1; }' >> $(B)/avant/bt.c
	$(CC) $(CFLAGS) banc.c $(B)/avant/bt.c $(PILE) $(S)/classic/avdtp.c $(S)/classic/avdtp_acceptor.c -o $@

$(B)/apres $(B)/avant:
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all avant clean
