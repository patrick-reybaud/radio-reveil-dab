# Mise à jour par GitHub, sur le poste :
#   - la logique de la radio (majauto.c) sur plusieurs jours simulés, face à un module qui a des pannes ;
#   - la fiche signée (esp32/main/majfiche.c), avec le mbedTLS d'ESP-IDF et une signature d'OpenSSL.
#   make -C tests/majauto            (V=1 pour les traces ; IDF_PATH si ESP-IDF n'est pas dans ~/esp/esp-idf)
ROOT := ../..
B := build
IDF_PATH ?= $(HOME)/esp/esp-idf
TLS := $(IDF_PATH)/components/mbedtls/mbedtls
APP := $(ROOT)/firmware/App
WARN := -Wall -Wextra -Wshadow -Wno-unused-parameter -Wno-unused-function
CFLAGS := -std=gnu11 -O1 -g -fsanitize=address,undefined $(WARN)
INC := -Istubs $(addprefix -I$(APP)/,bt app clock radio replay storage audio)

all: run-majauto run-fiche

run-majauto: $(B)/test_majauto
	$(B)/test_majauto $(if $(V),-v)

run-fiche: $(B)/test_fiche $(B)/fiche.txt
	$(B)/test_fiche $(B)/fiche.txt $(B)/cle.pub $(B)/autre.pub

$(B)/test_majauto: test_majauto.c majauto_host.c $(APP)/bt/majauto.c $(APP)/bt/majauto.h $(APP)/bt/maj_version.h \
  $(APP)/bt/fwupdate.h $(APP)/storage/settings.h $(wildcard stubs/*.h) | $(B)
	$(CC) $(CFLAGS) $(INC) test_majauto.c majauto_host.c -o $@

TLS_SRC := $(wildcard $(TLS)/library/*.c)
TLS_OBJ := $(patsubst $(TLS)/library/%.c,$(B)/tls/%.o,$(TLS_SRC))
$(B)/tls/%.o: $(TLS)/library/%.c | $(B)/tls
	$(CC) -O2 -w -I$(TLS)/include -I$(TLS)/library -c $< -o $@
$(B)/libtls.a: $(TLS_OBJ)
	ar rcs $@ $^

$(B)/test_fiche: test_fiche.c $(ROOT)/esp32/main/majfiche.c $(ROOT)/esp32/main/majfiche.h $(B)/libtls.a
	$(CC) $(CFLAGS) -I$(TLS)/include -I$(ROOT)/esp32/main -I$(APP)/bt test_fiche.c $(ROOT)/esp32/main/majfiche.c $(B)/libtls.a -o $@

# Une fiche signée comme le fait scripts/publier_maj.py, avec des clés d'un jour
$(B)/fiche.txt: fiche_essai.sh | $(B)
	sh fiche_essai.sh $(B)

$(B) $(B)/tls:
	mkdir -p $@

.PHONY: all run-majauto run-fiche
