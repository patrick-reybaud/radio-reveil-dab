/* Sons de l'utilisateur dans le simulateur.
 *
 * SIM_SON=un.mp3,deux.mp3 : dépose ces fichiers comme le ferait la page de configuration, par le
 * vrai chemin de réception (audio/sons.c), sous le nom du fichier sans son extension. Ils restent
 * dans la flash simulée (extflash_sim.c) d'un lancement à l'autre. SIM_SON_VIDE=1 : les efface tous
 * d'abord.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "btlink_proto.h"
#include "sim.h"
#include "sons.h"

static void put(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "SIM_SON : %s illisible\n", path);
        return;
    }
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    const char *dot = strrchr(base, '.');
    char m[BL_MSG_MAX];
    snprintf(m, sizeof m, "SON NOM %.*s", (int)(dot && dot - base < SON_NAME_MAX - 1 ? dot - base : SON_NAME_MAX - 1), base);
    sons_message(m);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    snprintf(m, sizeof m, "FILE SON %ld", size);
    sons_message(m);
    uint8_t buf[BL_PCM_BYTES];
    uint32_t crc = 0, off = 0;
    size_t n;
    while (sons_rx_active() && (n = fread(buf, 1, sizeof buf, f)) > 0) {
        crc = bl_crc32(crc, buf, n);
        sons_rx_data(off, buf, (uint32_t)((n + 3) & ~(size_t)3));
        off += (uint32_t)n;
    }
    fclose(f);
    if (sons_rx_active()) {
        snprintf(m, sizeof m, "FILE END %08lx", (unsigned long)crc);
        sons_message(m);
    }
}

void sim_sons_init(void)
{
    sons_init();
    if (getenv("SIM_SON_VIDE"))
        for (int i = 0; i < SONS_MAX; i++) {
            char m[BL_MSG_MAX];
            snprintf(m, sizeof m, "SON DEL %d", i);
            sons_message(m);
        }
    sons_take_deleted();
    const char *list = getenv("SIM_SON");
    if (!list)
        return;
    char *copy = strdup(list);
    for (char *p = strtok(copy, ","); p; p = strtok(NULL, ","))
        put(p);
    free(copy);
}
