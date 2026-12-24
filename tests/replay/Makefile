# Essais du replay et des radios en ligne sur le poste : canaux de données, lecture de l'Open API et de
# l'annuaire radio-browser.info, lecteur et catalogues.
#   make -C tests/replay            (ffmpeg fabrique les sons d'essai)
#   make -C tests/replay web        (face aux vrais serveurs : annuaire et flux captés à l'instant)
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

# Radios en ligne à bas débit, écoutées comme des directs : MP3 à 22,05, 24 et 32 kHz, AAC à 32 kHz,
# et, sur un Mac (afconvert), du HE-AAC v2 comme en donnent les flux « lofi ». Chaque fichier dure 200 s.
DIRECT_MP3 := essai_22 essai_24 essai_32
DIRECT_AAC := essai_32
ifneq ($(shell command -v afconvert),)
DIRECT_AAC += essai_he
endif
DIRECT_FILES := $(foreach f,$(DIRECT_MP3),$(B)/$(f).mp3) $(foreach f,$(DIRECT_AAC),$(B)/$(f).aac)
DIRECT := $(foreach f,$(DIRECT_MP3),--direct $(B)/$(f).mp3 M 200) $(foreach f,$(DIRECT_AAC),--direct $(B)/$(f).aac A 200)
# Du MPEG couche II, à 48 et à 22,05 kHz : servi sous le même type que le MP3, le poste ne le décode pas.
# Le module doit le refuser ; s'il passait quand même, le lecteur doit renoncer en le disant.
MUET := essai_c2 essai_c2_22
MUET_FILES := $(foreach f,$(MUET),$(B)/$(f).mp2)

all: $(B)/test_chan $(B)/test_api $(B)/test_m4a $(B)/test_wradio $(B)/test_player $(B)/essai.mp3 $(M4A_FILES) $(DIRECT_FILES) $(MUET_FILES)
	$(B)/test_chan | tail -1
	$(B)/test_api
	$(B)/test_m4a $(foreach f,$(M4A),$(B)/$(f).m4a $(B)/$(f).aac)
	$(B)/test_wradio annuaire_essai.json $(B)/essai.mp3 $(B)/essai.aac $(B)/essai_44.aac \
	  $(foreach f,$(MUET),--flux $(B)/$(f).mp2 O) $(foreach f,$(DIRECT_MP3),--flux $(B)/$(f).mp3 M) $(foreach f,$(DIRECT_AAC),--flux $(B)/$(f).aac A)
	$(B)/test_player $(B)/essai.mp3 $(B)/essai.aac $(B)/essai_44.aac $(DIRECT) $(foreach f,$(MUET),--muet $(B)/$(f).mp2 200)

# Face aux vrais serveurs : réponses de l'annuaire (comptées aussi par compte_annuaire.py, un autre
# programme) et flux de quelques stations, captés à l'instant puis écoutés par le lecteur de la radio
web: $(B)/test_wradio $(B)/test_player $(B)/essai.mp3 $(B)/essai.aac $(B)/essai_44.aac
	sh web.sh $(B)

$(B)/test_wradio: test_wradio.c $(MODEM)/wradio.c $(MODEM)/wradio.h | $(B)
	$(CC) $(CFLAGS) test_wradio.c $(MODEM)/wradio.c -o $@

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
                  $(REPLAY)/wrcat.c $(REPLAY)/wrfav.c $(REPLAY)/webradio.h $(REPLAY)/replay.h \
                  $(ROOT)/firmware/App/bt/resample.c $(ROOT)/firmware/App/clock/tz_europe.c \
                  $(ROOT)/firmware/App/storage/blob.c $(B)/libfaad.a | $(B)
	$(CC) $(CFLAGS) -Istubs -DRP_BIG= -DRP_LIVE_START=0xFFFC0000u -I$(ROOT)/firmware/App/clock -I$(ROOT)/firmware/App/app -I$(ROOT)/firmware/App/storage \
	  -I$(ROOT)/firmware/App/radio -I$(FAAD)/include \
	  -I$(ROOT)/firmware/Middlewares/Third_Party/minimp3 $(filter %.c %.a,$^) -lm -o $@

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

# Le même accord, aux fréquences et débits des radios en ligne à bas débit
$(B)/essai_22.mp3: | $(B)
	ffmpeg -v error -f lavfi -i "$(SON)" -codec:a libmp3lame -b:a 64k -ar 22050 -write_xing 0 -id3v2_version 0 -y $@
$(B)/essai_24.mp3: | $(B)
	ffmpeg -v error -f lavfi -i "$(SON)" -codec:a libmp3lame -b:a 56k -ar 24000 -write_xing 0 -id3v2_version 0 -y $@
$(B)/essai_32.mp3: | $(B)
	ffmpeg -v error -f lavfi -i "$(SON)" -codec:a libmp3lame -b:a 96k -ar 32000 -write_xing 0 -id3v2_version 0 -y $@
$(B)/essai_32.aac: | $(B)
	ffmpeg -v error -f lavfi -i "$(SON)" -codec:a aac -b:a 96k -ar 32000 -f adts -y $@
$(B)/essai_c2.mp2: | $(B)
	ffmpeg -v error -f lavfi -i "$(SON)" -codec:a mp2 -b:a 192k -y $@
$(B)/essai_c2_22.mp2: | $(B)
	ffmpeg -v error -f lavfi -i "$(SON)" -codec:a mp2 -b:a 64k -ar 22050 -y $@
# HE-AAC v2 (AAC, SBR et stéréo paramétrique), signalé dans le flux et non dans l'en-tête des trames
$(B)/essai_he.aac: | $(B)
	ffmpeg -v error -f lavfi -i "$(SON)" -y $(B)/essai.wav
	afconvert -f adts -d aacp -b 32000 $(B)/essai.wav $@
	rm -f $(B)/essai.wav

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean web
