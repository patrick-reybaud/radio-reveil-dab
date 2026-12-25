#include "sonscat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

sonscat_result_t sonscat_command(sonscat_t *list, const char *cmd, int *slot)
{
    if (strncmp(cmd, "SON ", 4))
        return SONSCAT_NOT_MINE;
    if (!strncmp(cmd, "SON = ", 6)) {
        /* « SON = <n> <taille> <nom> » : le nom peut contenir des espaces */
        char *end;
        long s = strtol(cmd + 6, &end, 10);
        if (*end != ' ')
            return SONSCAT_MORE;
        unsigned long size = strtoul(end + 1, &end, 10);
        if (*end != ' ' || !end[1])
            return SONSCAT_MORE;
        /* les emplacements arrivent dans l'ordre : un retour en arrière est le début d'une autre
         * liste, la précédente s'étant arrêtée en route (radio redémarrée) */
        if (list->n && (int)s <= list->it[list->n - 1].slot)
            memset(list, 0, sizeof *list);
        if (list->n < SONSCAT_MAX) {
            list->it[list->n].slot = (int)s;
            list->it[list->n].size = (uint32_t)size;
            snprintf(list->it[list->n].name, sizeof list->it[list->n].name, "%s", end + 1);
            list->n++;
        }
        return SONSCAT_MORE;
    }
    if (!strncmp(cmd, "SON FIN ", 8)) {
        int n = 0, slots = 0;
        unsigned long max = 0;
        sscanf(cmd + 8, "%d %d %lu", &n, &slots, &max);
        if (n < list->n)            /* des lignes d'une liste précédente, interrompue */
            memset(list, 0, sizeof *list);
        list->slots = slots;
        list->max_bytes = (uint32_t)max;
        return SONSCAT_LIST_DONE;
    }
    if (!strncmp(cmd, "SON DEL OK ", 11)) {
        *slot = atoi(cmd + 11);
        return SONSCAT_DEL_OK;
    }
    if (!strncmp(cmd, "SON DEL ERR", 11)) {
        *slot = atoi(cmd + 11);
        return SONSCAT_DEL_ERR;
    }
    return SONSCAT_MORE;
}

size_t sonscat_json(const sonscat_t *list, bool ok, char *buf, size_t size)
{
    if (!ok)
        return (size_t)snprintf(buf, size, "{\"ok\":false}");
    size_t len = (size_t)snprintf(buf, size, "{\"ok\":true,\"places\":%d,\"max\":%lu,\"sons\":[", list->slots > 0 ? list->slots : 0,
                                  (unsigned long)list->max_bytes);
    for (int i = 0; i < list->n && len < size; i++) {
        len += (size_t)snprintf(buf + len, size - len, "%s{\"i\":%d,\"octets\":%lu,\"nom\":\"", i ? "," : "", list->it[i].slot,
                                (unsigned long)list->it[i].size);
        for (const char *p = list->it[i].name; *p && len + 8 < size; p++) {
            if (*p == '"' || *p == '\\')
                buf[len++] = '\\';
            buf[len++] = (unsigned char)*p < 0x20 ? ' ' : *p;
        }
        if (len < size)
            len += (size_t)snprintf(buf + len, size - len, "\"}");
    }
    if (len < size)
        len += (size_t)snprintf(buf + len, size - len, "]}");
    if (len >= size) {              /* ne devrait pas arriver : le tampon est prévu pour la liste entière */
        len = (size_t)snprintf(buf, size, "{\"ok\":false}");
    }
    return len;
}

bool sonscat_name_taken(const sonscat_t *list, const char *name)
{
    for (int i = 0; i < list->n; i++)
        if (!strcmp(list->it[i].name, name))
            return true;
    return false;
}

/* Le caractère est-il dans les polices de la radio (sim/fonts_src/gen_fonts.sh) ? */
static bool shown(uint32_t c)
{
    return (c >= 0x20 && c <= 0x7E) || (c >= 0xA0 && c <= 0x17F) || c == 0x2013 || c == 0x2014 ||
           (c >= 0x2018 && c <= 0x201E) || c == 0x2026 || c == 0x20AC;
}

void sonscat_clean_name(const char *in, char *out)
{
    size_t n = 0;
    bool gap = false;               /* une espace attend d'être écrite : jamais deux de suite, ni au bout */
    /* sans l'extension */
    size_t len = strlen(in);
    const char *dot = strrchr(in, '.');
    if (dot && dot != in && strlen(dot) <= 5)
        len = (size_t)(dot - in);
    for (size_t i = 0; i < len;) {
        unsigned char b = (unsigned char)in[i];
        uint32_t c;
        size_t k = b < 0x80 ? 1 : (b & 0xE0) == 0xC0 ? 2 : (b & 0xF0) == 0xE0 ? 3 : (b & 0xF8) == 0xF0 ? 4 : 0;
        bool whole = k && i + k <= len;
        for (size_t j = 1; whole && j < k; j++)
            whole = ((unsigned char)in[i + j] & 0xC0) == 0x80;
        if (!whole) {
            c = ' ';                /* octet qui n'est pas de l'UTF-8 : lui seul est passé */
            k = 1;
        } else {
            c = k == 1 ? b : b & (0xFFu >> (k + 1));
            for (size_t j = 1; j < k; j++)
                c = c << 6 | ((unsigned char)in[i + j] & 0x3F);
        }
        const char *src = in + i;
        i += k;
        if (c == '_' || c == '\t')
            c = ' ';                /* les noms de fichiers en sont pleins */
        if (c == '"')
            c = '\'';
        if (c == '\\' || c == '/')
            c = '-';
        if (!shown(c)) {
            c = ' ';
            k = 1;
        }
        if (c == ' ') {
            gap = n > 0;
            continue;
        }
        size_t need = (c < 0x80 ? 1 : k) + (gap ? 1 : 0);
        if (n + need > SONSCAT_NAME - 1)
            break;
        if (gap)
            out[n++] = ' ';
        gap = false;
        if (c < 0x80)
            out[n++] = (char)c;     /* peut avoir été remplacé : pas de recopie de l'entrée */
        else {
            memcpy(out + n, src, k);
            n += k;
        }
    }
    out[n] = 0;
    if (!n)
        strcpy(out, "Son");
}

size_t sonscat_url_decode(const char *in, char *out, size_t size)
{
    size_t n = 0;
    for (; *in && n + 1 < size; in++) {
        if (*in == '%' && in[1] && in[2]) {
            char hex[3] = {in[1], in[2], 0}, *end;
            long v = strtol(hex, &end, 16);
            if (end == hex + 2 && v > 0) {
                out[n++] = (char)v;
                in += 2;
                continue;
            }
        }
        out[n++] = *in == '+' ? ' ' : *in;
    }
    out[n] = 0;
    return n;
}

const char *sonscat_error_text(const char *cause)
{
    static const struct {
        const char *cause, *text;
    } t[] = {
        {"plein", "Tous les emplacements du poste sont pris : supprimez un son d'abord."},
        {"taille", "Le poste refuse cette taille de fichier."},
        {"nom deja pris", "Un son porte déjà ce nom : supprimez-le d'abord, ou renommez le fichier."},
        {"pas un MP3", "Ce fichier n'est pas un MP3 que le poste sait lire."},
        {"flash externe", "La mémoire du poste a refusé le fichier."},
        {"crc", "Le fichier est mal arrivé au poste : réessayez."},
        {"incomplet", "Le fichier est mal arrivé au poste : réessayez."},
    };
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++)
        if (!strcmp(cause, t[i].cause))
            return t[i].text;
    return cause[0] ? "Le poste a refusé le fichier." : "Le poste ne répond pas.";
}
