#include "wcfg.h"

#include <stdio.h>
#include <string.h>

#include "btlink_proto.h"

uint16_t wcfg_crc(const char *ssid, const char *pass)
{
    uint8_t b[WCFG_SSID_MAX + WCFG_PASS_MAX];
    size_t n = strnlen(ssid, WCFG_SSID_MAX), p = strnlen(pass, WCFG_PASS_MAX);
    memcpy(b, ssid, n);
    memcpy(b + n, pass, p);
    return bl_crc16(b, n + p);
}

static wcfg_result_t bad(wcfg_t *w, const char **why, const char *cause)
{
    memset(w, 0, sizeof *w);
    *why = cause;
    return WCFG_BAD;
}

wcfg_result_t wcfg_command(wcfg_t *w, const char *cmd, const char **why)
{
    *why = "";
    if (strncmp(cmd, "WSET ", 5))
        return WCFG_NOT_MINE;
    const char *a = cmd + 5;
    if (!strcmp(a, "-")) {
        memset(w, 0, sizeof *w);
        return WCFG_FORGET;
    }
    if (!strncmp(a, "S ", 2)) {
        size_t n = strlen(a + 2);
        memset(w, 0, sizeof *w);
        if (!n || n > WCFG_SSID_MAX)
            return bad(w, why, "NOM");
        memcpy(w->ssid, a + 2, n);
        w->open = true;
        return WCFG_MORE;
    }
    if (!strncmp(a, "P ", 2)) {
        size_t n = strlen(a + 2), have = strlen(w->pass);
        if (!w->open)
            return bad(w, why, "INCOMPLET");     /* le début s'est perdu */
        if (have + n > WCFG_PASS_MAX)
            return bad(w, why, "LONG");
        memcpy(w->pass + have, a + 2, n);
        return WCFG_MORE;
    }
    if (!strncmp(a, "GO ", 3)) {
        unsigned n = 0, p = 0, crc = 0;
        if (!w->open || sscanf(a + 3, "%u %u %x", &n, &p, &crc) != 3 || n != strlen(w->ssid) || p != strlen(w->pass) ||
            crc != wcfg_crc(w->ssid, w->pass))
            return bad(w, why, "INCOMPLET");
        w->open = false;
        return WCFG_SAVE;
    }
    return bad(w, why, "COMMANDE");
}
