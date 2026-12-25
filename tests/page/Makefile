# Page de configuration du module (esp32/main/page.html) : son script est-il du JavaScript correct ?
# Une faute de frappe y rend toute la page muette, et rien d'autre ne la compile.    make -C tests/page
# Pour l'essayer dans un navigateur, face à un faux poste : python3 tests/page/faux_poste.py
ROOT := ../..
B := build

all: | $(B)
	@awk -v RS='<script>' 'NR==2{sub(/<\/script>.*/,""); print}' $(ROOT)/esp32/main/page.html > $(B)/page.js
	@node --check $(B)/page.js && echo "page : script correct"

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
