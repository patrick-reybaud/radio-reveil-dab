#include "host.h"
/* La flash externe passe par storage/extflash.c, le vrai, posé sur le pilote simulé de test_maj.c */
#include "../../firmware/App/storage/extflash.c"
#include "../../firmware/App/bt/fwupdate.c"
/* Un redémarrage remet la mémoire à zéro */
void host_app_ram_clear(void)
{
    opened = false;
    memset(&up, 0, sizeof up);
    memset(key, 0, sizeof key);
    memset(chunk, 0, sizeof chunk);
    ui_loops = 0;
}
