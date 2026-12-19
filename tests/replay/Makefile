# Essais du replay sur le poste : canaux de données, lecture de l'Open API, lecteur et catalogue.
#   make -C tests/replay            (ffmpeg fabrique le MP3 d'essai)
ROOT := ../..
B := build
REPLAY := $(ROOT)/firmware/App/replay
MODEM := $(ROOT)/esp32/main
CJSON ?= $(HOME)/esp/esp-idf-v5.5.6/components/json/cJSON
CFLAGS := -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-deprecated-declarations \
  -I$(REPLAY) -I$(MODEM) -I$(ROOT)/firmware/App/bt

all: $(B)/test_chan $(B)/test_api $(B)/test_player $(B)/essai.mp3
	$(B)/test_chan | tail -1
	$(B)/test_api
	$(B)/test_player $(B)/essai.mp3

$(B)/test_chan: test_chan.c $(MODEM)/chan.c $(REPLAY)/rpchan.c | $(B)
	$(CC) $(CFLAGS) $^ -o $@

$(B)/test_api: test_api.c $(MODEM)/rpapi.c $(CJSON)/cJSON.c | $(B)
	$(CC) $(CFLAGS) -I$(CJSON) $^ -o $@

$(B)/test_player: test_player.c $(REPLAY)/rpplayer.c $(REPLAY)/rpcat.c $(REPLAY)/rpfav.c $(REPLAY)/rpchan.c $(MODEM)/chan.c \
                  $(ROOT)/firmware/App/bt/resample.c $(ROOT)/firmware/App/clock/tz_europe.c \
                  $(ROOT)/firmware/App/storage/blob.c | $(B)
	$(CC) $(CFLAGS) -Istubs -DRP_BIG= -I$(ROOT)/firmware/App/clock -I$(ROOT)/firmware/App/app -I$(ROOT)/firmware/App/storage \
	  -I$(ROOT)/firmware/Middlewares/Third_Party/minimp3 $^ -lm -o $@

# Accord de trois sons qui varie lentement, au format des émissions de Radio France
$(B)/essai.mp3: | $(B)
	ffmpeg -v error -f lavfi -i "aevalsrc='0.2*sin(2*PI*220*t)+0.15*sin(2*PI*(660+60*sin(t/3))*t)|0.2*sin(2*PI*331*t):s=44100:d=200'" \
	  -codec:a libmp3lame -b:a 128k -joint_stereo 1 -write_xing 0 -id3v2_version 0 -y $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
