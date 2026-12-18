# Essais sur Mac de la logique du modem qui ne dépend pas d'ESP-IDF.   make -C tests/modem
ROOT := ../..
B := build
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -I$(ROOT)/esp32/main

all: $(B)/test_trial
	$(B)/test_trial

$(B)/test_trial: test_trial.c $(ROOT)/esp32/main/trial.c $(ROOT)/esp32/main/trial.h | $(B)
	$(CC) $(CFLAGS) test_trial.c $(ROOT)/esp32/main/trial.c -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
