# Page de configuration du module (esp32/main/page.html) : son script est-il du JavaScript correct ?
# Et la mesure de l'enceinte par le micro est-elle juste (test_mesure.js) ?
# Une faute de frappe y rend toute la page muette, et rien d'autre ne la compile.    make -C tests/page
# Pour l'essayer dans un navigateur, face à un faux poste : python3 tests/page/faux_poste.py
ROOT := ../..
B := build

all: | $(B)
	@awk -v RS='<script>' 'NR==2{sub(/<\/script>.*/,""); print}' $(ROOT)/esp32/main/page.html > $(B)/page.js
	@node --check $(B)/page.js && echo "page : script correct"
	@$(CC) -std=gnu11 -O1 -I$(ROOT)/firmware/App/audio ../duo/test_bips.c $(ROOT)/firmware/App/audio/bips.c -lm -o $(B)/test_bips && $(B)/test_bips $(B) > $(B)/bips.log
	@node test_mesure.js > $(B)/mesure.log || (grep ÉCHEC $(B)/mesure.log; false)
	@tail -1 $(B)/mesure.log

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
