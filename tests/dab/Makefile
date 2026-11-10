# Tests hôte de la bibliothèque DAB (firmware/App/dab).
#   make test   génère les vecteurs avec le Python de référence (dab_test/) et compare
#   make arm    compile la bibliothèque pour le Cortex-M7 (sans warning)

DAB := ../../firmware/App/dab
PY ?= ../../dab_test/.venv/bin/python -I
CC := clang
CFLAGS := -std=c99 -O1 -g -Wall -Wextra -Wpedantic -Werror -fsanitize=address,undefined -I$(DAB)
ARM_CC := arm-none-eabi-gcc
ARM_CFLAGS := -std=c99 -mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard -O2 -Wall -Wextra -Werror
B := build
SRC := $(wildcard $(DAB)/*.c)
BITRATES := 32 48 88 192

.PHONY: test arm clean

test: $(B)/test_rs $(B)/test_sf $(B)/test_fic $(B)/test_pad
	$(PY) gen_rs.py $(B)/rs.bin
	$(B)/test_rs $(B)/rs.bin
	@for b in $(BITRATES); do \
		$(PY) gen_sf.py $$b $$b $(B)/sf$$b.bin $(B)/sf$$b.exp && \
		$(B)/test_sf $$b $(B)/sf$$b.bin $(B)/sf$$b.exp || exit 1; done
	$(PY) gen_fic.py $(B)/fic.bin $(B)/fic.txt
	$(B)/test_fic $(B)/fic.bin $(B)/fic.txt
	$(PY) gen_pad.py $(B)/pad.bin $(B)/pad.txt $(B)/image.bin
	$(B)/test_pad $(B)/pad.bin $(B)/pad.txt $(B)/image.bin
	@echo "Tous les tests DAB passent."

$(B)/test_%: test_%.c $(SRC) $(wildcard $(DAB)/*.h) test.h | $(B)
	$(CC) $(CFLAGS) $< $(SRC) -o $@

arm: | $(B)
	@for f in $(SRC); do $(ARM_CC) $(ARM_CFLAGS) -c $$f -o $(B)/$$(basename $$f .c).o || exit 1; done
	arm-none-eabi-size $(B)/dab_*.o

$(B):
	mkdir -p $(B)

clean:
	rm -rf $(B)
