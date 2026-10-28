/* Commandes physiques : joystick 5 directions et bouton bleu Wakeup (PC13). Sondées par la
 * tâche UI toutes les ~20 ms ; les actions appellent ui_key() et app_*. */
#ifndef INPUT_H
#define INPUT_H

void input_init(void);
void input_poll(void);
/* Ignore l'appui en cours sur le bouton Wakeup jusqu'à son relâchement (il vient de sortir
 * la carte de l'arrêt complet) */
void input_ignore_press(void);

#endif
