#include "host.h"
#include "../../firmware/App/bt/fwupdate.c"
/* Un redémarrage remet la mémoire à zéro */
void host_app_ram_clear(void)
{
    memset(&up, 0, sizeof up);
    memset(key, 0, sizeof key);
    memset(chunk, 0, sizeof chunk);
    ui_loops = 0;
}
