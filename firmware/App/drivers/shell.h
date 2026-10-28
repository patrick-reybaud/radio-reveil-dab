/* Console de commandes sur le port série du ST-LINK (essais et diagnostic à distance).
 * La réception tourne dans sa propre tâche ; les commandes s'exécutent dans la tâche UI
 * (shell_poll), qui seule peut toucher à LVGL. Taper « help » pour la liste. */
#ifndef SHELL_H
#define SHELL_H

void shell_init(void);
void shell_poll(void);

#endif
