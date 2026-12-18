#include "host.h"
#define main boot_main
#include "../../firmware/boot/boot.c"
/* Coupure de courant : la RAM est perdue */
void host_boot_ram_lost(void)
{
    fault_mark[0] = 0xA5C3F00Fu;
    fault_mark[1] = 0x0BADF00Du;
}
