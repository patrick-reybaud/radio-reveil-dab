# Essais du replay sur le poste : canaux de données, lecture de l'Open API, lecteur et catalogue.
#   make -C tests/replay            (ffmpeg fabrique le MP3 d'essai)
ROOT := ../..
B := build
REPLAY := $(ROOT)/firmware/App/replay
MODEM := $(ROOT)/esp32/main
CJSON ?= $(HOME)/esp/esp-idf-v5.5.6/components/json/cJSON
CFLAGS := -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-deprecated-declarations \
  -I$(REPLAY) -I$(MODEM) -I$(ROOT)/firmware/App/bt

# Fichiers M4A d'essai, à la façon de ceux de Radio France (AAC LC, 48 kHz, 192 kbit/s, table en tête) ;
# le même son, table à la fin (le modem doit aller la chercher) ; mono à 44,1 kHz ; stéréo à 44,1 kHz ;
# et entrelacé avec une piste d'images, donc morcelé en centaines de groupes de trames qui ne se
# suivent pas dans le fichier. Référence de chacun : le flux ADTS qu'en tire ffmpeg.
M4A := essai essai_fin essai_mono essai_44 essai_morcele
M4A_FILES := $(foreach f,$(M4A),$(B)/$(f).m4a $(B)/$(f).aac)
SON := aevalsrc='0.2*sin(2*PI*220*t)+0.15*sin(2*PI*(660+60*sin(t/3))*t)|0.2*sin(2*PI*331*t):s=48000:d=200'

all: $(B)/test_chan $(B)/test_api $(B)/test_m4a $(B)/test_player $(B)/essai.mp3 $(M4A_FILES)
	$(B)/test_chan | tail -1
	$(B)/test_api
	$(B)/test_m4a $(foreach f,$(M4A),$(B)/$(f).m4a $(B)/$(f).aac)
	$(B)/test_player $(B)/essai.mp3 $(B)/essai.aac $(B)/essai_44.aac

$(B)/test_chan: test_chan.c $(MODEM)/chan.c $(REPLAY)/rpchan.c | $(B)
	$(CC) $(CFLAGS) $^ -o $@

$(B)/test_api: test_api.c $(MODEM)/rpapi.c $(CJSON)/cJSON.c | $(B)
	$(CC) $(CFLAGS) -I$(CJSON) $^ -o $@

$(B)/test_m4a: test_m4a.c $(MODEM)/m4a.c $(MODEM)/m4a.h | $(B)
	$(CC) $(CFLAGS) test_m4a.c $(MODEM)/m4a.c -o $@

$(B)/essai.m4a: | $(B)
	ffmpeg -v error -f lavfi -i "$(SON)" -codec:a aac -b:a 192k -movflags +faststart -y $@
$(B)/essai_fin.m4a: | $(B)
	ffmpeg -v error -f lavfi -i "$(SON)" -codec:a aac -b:a 192k -y $@
$(B)/essai_mono.m4a: | $(B)
	ffmpeg -v error -f lavfi -i "$(SON)" -codec:a aac -b:a 64k -ac 1 -ar 44100 -movflags +faststart -y $@
$(B)/essai_44.m4a: | $(B)
	ffmpeg -v error -f lavfi -i "$(SON)" -codec:a aac -b:a 128k -ar 44100 -movflags +faststart -y $@
$(B)/essai_morcele.m4a: | $(B)
	ffmpeg -v error -f lavfi -i "$(SON)" -f lavfi -i "testsrc=size=64x48:rate=10:duration=200" -codec:a aac -b:a 96k \
	  -codec:v mpeg4 -q:v 20 -movflags +faststart -f mp4 -y $@
$(B)/%.aac: $(B)/%.m4a
	ffmpeg -v error -i $< -vn -codec copy -f adts -y $@

$(B)/test_player: test_player.c $(REPLAY)/rpplayer.c $(REPLAY)/rpcat.c $(REPLAY)/rpfav.c $(REPLAY)/rpchan.c $(MODEM)/chan.c \
                  $(ROOT)/firmware/App/bt/resample.c $(ROOT)/firmware/App/clock/tz_europe.c \
                  $(ROOT)/firmware/App/storage/blob.c $(B)/libfaad.a | $(B)
	$(CC) $(CFLAGS) -Istubs -DRP_BIG= -I$(ROOT)/firmware/App/clock -I$(ROOT)/firmware/App/app -I$(ROOT)/firmware/App/storage \
	  -I$(ROOT)/firmware/App/radio -I$(FAAD)/include \
	  -I$(ROOT)/firmware/Middlewares/Third_Party/minimp3 $^ -lm -o $@

# Le décodeur AAC de la radio (FAAD2), avec les options de la carte (firmware/CMakeLists.txt) : c'est
# lui qui lit les émissions en AAC. Sa mémoire passe par les fonctions de l'essai, qui la comptent.
FAAD := $(ROOT)/firmware/Middlewares/Third_Party/faad2
FAAD_SRC := $(wildcard $(FAAD)/libfaad/*.c)
$(B)/libfaad.a: $(FAAD_SRC) | $(B)
	mkdir -p $(B)/faad
	cd $(B)/faad && $(CC) -O2 -w -DFAAD_DAB_ONLY -DHAVE_STDINT_H=1 -DHAVE_INTTYPES_H=1 -DHAVE_STRING_H=1 -DHAVE_MEMCPY=1 \
	  -DHAVE_LRINTF=1 -DPACKAGE_VERSION='"2.11.2"' -Dmalloc=faad_port_malloc -Dfree=faad_port_free \
	  -I$(abspath $(FAAD))/include -I$(abspath $(FAAD))/libfaad -c $(abspath $(FAAD_SRC))
	ar rcs $@ $(B)/faad/*.o

# Accord de trois sons qui varie lentement, au format des émissions de Radio France
$(B)/essai.mp3: | $(B)
	ffmpeg -v error -f lavfi -i "aevalsrc='0.2*sin(2*PI*220*t)+0.15*sin(2*PI*(660+60*sin(t/3))*t)|0.2*sin(2*PI*331*t):s=44100:d=200'" \
	  -codec:a libmp3lame -b:a 128k -joint_stereo 1 -write_xing 0 -id3v2_version 0 -y $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
