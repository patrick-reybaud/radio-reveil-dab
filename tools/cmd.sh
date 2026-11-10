#!/bin/sh
# Envoie une commande à la console de la carte et affiche la réponse : cmd.sh "status" [durée]
DIR="$(cd "$(dirname "$0")/.." && pwd)"
exec "$DIR/dab_test/.venv/bin/python" "$DIR/tools/console.py" -t "${2:-1.5}" -s "$1"
