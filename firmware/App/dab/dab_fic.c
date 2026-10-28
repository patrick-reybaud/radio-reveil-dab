/* Décodage du FIC : ensemble, services audio, sous-canaux, labels, PTy, heure. */
#include <string.h>

#include "dab_charset.h"
#include "dab_crc.h"
#include "dab_fic.h"

/* Débit (kbit/s) des 64 entrées de la table UEP (forme courte FIG 0/1) */
static const uint16_t uep_bitrates[64] = {
    32, 32, 32, 32, 32, 48, 48, 48, 48, 48, 56, 56, 56, 56, 64, 64,
    64, 64, 64, 80, 80, 80, 80, 80, 96, 96, 96, 96, 96, 112, 112, 112,
    112, 128, 128, 128, 128, 128, 160, 160, 160, 160, 160, 192, 192, 192, 192, 192,
    224, 224, 224, 224, 224, 256, 256, 256, 256, 256, 320, 320, 320, 384, 384, 384,
};
static const uint8_t eep_a_div[4] = {12, 8, 6, 4};     /* taille = débit/8 * diviseur */
static const uint8_t eep_b_div[4] = {27, 21, 18, 15};  /* taille = débit/32 * diviseur */

#define MJD_1970 40587  /* jour julien modifié du 1er janvier 1970 */

void dab_fic_init(dab_ensemble_t *ens)
{
    memset(ens, 0, sizeof(*ens));
}

static dab_service_t *service(dab_ensemble_t *ens, uint16_t sid)
{
    for (int i = 0; i < ens->n_services; i++)
        if (ens->services[i].sid == sid)
            return &ens->services[i];
    if (ens->n_services >= DAB_FIC_MAX_SERVICES)
        return NULL;
    dab_service_t *svc = &ens->services[ens->n_services++];
    memset(svc, 0, sizeof(*svc));
    svc->sid = sid;
    svc->subch = -1;
    svc->ascty = -1;
    ens->changed = true;
    return svc;
}

const dab_service_t *dab_fic_find(const dab_ensemble_t *ens, uint16_t sid)
{
    for (int i = 0; i < ens->n_services; i++)
        if (ens->services[i].sid == sid)
            return &ens->services[i];
    return NULL;
}

static void set_eid(dab_ensemble_t *ens, uint16_t eid)
{
    if (!ens->has_eid || ens->eid != eid)
        ens->changed = true;
    ens->has_eid = true;
    ens->eid = eid;
}

static void set_bitrate(dab_ensemble_t *ens, int subch, uint16_t kbps)
{
    if (ens->bitrate[subch] == 0)
        ens->changed = true;     /* nouveau sous-canal (signature Python : nombre de débits) */
    ens->bitrate[subch] = kbps;
}

static void fig0_1(dab_ensemble_t *ens, const uint8_t *d, int n)
{
    int p = 0;
    while (p + 3 <= n) {
        int subch = d[p] >> 2;
        if ((d[p + 2] & 0x80) == 0) {   /* forme courte : table UEP */
            set_bitrate(ens, subch, uep_bitrates[d[p + 2] & 0x3F]);
            p += 3;
            continue;
        }
        if (p + 4 > n)
            break;
        int option = (d[p + 2] >> 4) & 7, level = (d[p + 2] >> 2) & 3;
        int size = (d[p + 2] & 3) << 8 | d[p + 3];
        if (option == 0)
            set_bitrate(ens, subch, (uint16_t)(size / eep_a_div[level] * 8));
        else if (option == 1)
            set_bitrate(ens, subch, (uint16_t)(size / eep_b_div[level] * 32));
        p += 4;
    }
}

static void fig0_2(dab_ensemble_t *ens, const uint8_t *d, int n)
{
    int p = 0;
    while (p + 3 <= n) {
        uint16_t sid = (uint16_t)(d[p] << 8 | d[p + 1]);
        int num = d[p + 2] & 0x0F;
        p += 3;
        for (int i = 0; i < num; i++) {
            if (p + 2 > n)
                return;
            int tmid = d[p] >> 6, b1 = d[p + 1];
            int primary = (b1 >> 1) & 1;
            if (tmid == 0 && primary) {     /* audio en flux (MSC stream audio) */
                dab_service_t *svc = service(ens, sid);
                if (svc) {
                    int8_t subch = (int8_t)(b1 >> 2);
                    if (svc->subch != subch)
                        ens->changed = true;
                    svc->ascty = (int8_t)(d[p] & 0x3F);
                    svc->subch = subch;
                }
            }
            p += 2;
        }
    }
}

static void fig0_10(dab_ensemble_t *ens, const uint8_t *d, int n)
{
    /* rfu(1) MJD(17) LSI(1) rfu(1) UTC flag(1) heures(5) minutes(6) [secondes(6) ms(10)] */
    uint32_t v = (uint32_t)d[0] << 24 | (uint32_t)d[1] << 16 | (uint32_t)d[2] << 8 | d[3];
    bool long_form = (v >> 11) & 1;
    uint32_t sec = 0, ms = 0;
    if (long_form) {
        if (n < 6)
            return;
        sec = d[4] >> 2;
        ms = (uint32_t)(d[4] & 3) << 8 | d[5];
    }
    uint32_t mjd = (v >> 14) & 0x1FFFF, hours = (v >> 6) & 0x1F, minutes = v & 0x3F;
    if (hours > 23 || minutes > 59 || sec > 59 || ms > 999)
        return;
    ens->utc = ((int64_t)mjd - MJD_1970) * 86400 + hours * 3600 + minutes * 60 + sec;
    ens->utc_ms = (uint16_t)ms;
    ens->utc_long = long_form;
    ens->has_time = true;
    ens->time_seq++;
}

static void fig0_17(dab_ensemble_t *ens, const uint8_t *d, int n)
{
    /* SId(16) S/D(1) P/S(1) L(1) CC(1) rfa(4) [langue(8)] rfa(3) code international(5) [CC(8)]
     * (EN 300 401 v1.4 ; en v2 les drapeaux L et CC sont réservés et valent 0) */
    int p = 0;
    while (p + 4 <= n) {
        uint16_t sid = (uint16_t)(d[p] << 8 | d[p + 1]);
        bool l_flag = d[p + 2] & 0x20, cc_flag = d[p + 2] & 0x10;
        int q = p + 3 + (l_flag ? 1 : 0);
        if (q >= n)
            return;
        uint8_t pty = d[q] & 0x1F;
        p = q + 1 + (cc_flag ? 1 : 0);
        dab_service_t *svc = service(ens, sid);
        if (svc)
            svc->pty = pty;
    }
}

static void fig0(dab_ensemble_t *ens, const uint8_t *body, int len)
{
    int pd = (body[0] >> 5) & 1, ext = body[0] & 0x1F;
    const uint8_t *d = body + 1;
    int n = len - 1;
    if (ext == 0 && n >= 2)
        set_eid(ens, (uint16_t)(d[0] << 8 | d[1]));
    else if (ext == 1)
        fig0_1(ens, d, n);
    else if (ext == 2 && pd == 0)
        fig0_2(ens, d, n);
    else if (ext == 9 && n >= 1) {
        int lto = (d[0] & 0x1F) * 30;      /* par demi-heures */
        ens->lto_min = (int16_t)((d[0] & 0x20) ? -lto : lto);
        ens->has_lto = true;
    } else if (ext == 10 && n >= 4)
        fig0_10(ens, d, n);
    else if (ext == 17 && pd == 0)
        fig0_17(ens, d, n);
}

/* Label court : caractères dont le bit est à 1 dans le masque (bit 15 = 1er caractère) */
static void short_label(uint8_t charset, const uint8_t *raw, uint16_t mask, char *out, size_t size)
{
    uint8_t sel[16];
    size_t k = 0;
    for (int i = 0; i < 16; i++)
        if (mask & (0x8000 >> i))
            sel[k++] = raw[i];
    dab_label_to_utf8(charset, sel, k, out, size);
}

static void set_label(dab_ensemble_t *ens, char *dst, const char *src)
{
    if (strcmp(dst, src) != 0) {
        strcpy(dst, src);
        ens->changed = true;
    }
}

static void fig1(dab_ensemble_t *ens, const uint8_t *body, int len)
{
    uint8_t charset = body[0] >> 4, ext = body[0] & 7;
    bool other_ensemble = body[0] & 0x08;
    char label[DAB_LABEL_MAX];
    if (other_ensemble || len < 19 || (ext != 0 && ext != 1))
        return;
    uint16_t id = (uint16_t)(body[1] << 8 | body[2]);
    dab_label_to_utf8(charset, body + 3, 16, label, sizeof(label));
    bool has_mask = len >= 21;
    uint16_t mask = has_mask ? (uint16_t)(body[19] << 8 | body[20]) : 0;
    if (ext == 0) {
        set_eid(ens, id);
        set_label(ens, ens->label, label);
        if (has_mask)
            short_label(charset, body + 3, mask, ens->short_label, sizeof(ens->short_label));
    } else {
        dab_service_t *svc = service(ens, id);
        if (!svc)
            return;
        set_label(ens, svc->label, label);
        if (has_mask)
            short_label(charset, body + 3, mask, svc->short_label, sizeof(svc->short_label));
    }
}

bool dab_fic_feed(dab_ensemble_t *ens, const uint8_t *fic, size_t len)
{
    ens->changed = false;
    for (size_t i = 0; i + DAB_FIB_LEN <= len; i += DAB_FIB_LEN) {
        const uint8_t *fib = fic + i;
        if (!dab_crc_ccitt_ok(fib, DAB_FIB_LEN)) {
            ens->fib_bad++;
            continue;
        }
        ens->fib_ok++;
        int p = 0;
        while (p < 30 && fib[p] != 0xFF) {
            int type = fib[p] >> 5, length = fib[p] & 0x1F;
            const uint8_t *body = fib + p + 1;
            p += 1 + length;
            if (length == 0 || p > 30)
                break;
            if (type == 0)
                fig0(ens, body, length);
            else if (type == 1)
                fig1(ens, body, length);
        }
    }
    return ens->changed;
}

static bool is_audio(const dab_service_t *svc)
{
    return svc->subch >= 0;
}

bool dab_fic_complete(const dab_ensemble_t *ens)
{
    int audio = 0;
    if (!ens->label[0])
        return false;
    for (int i = 0; i < ens->n_services; i++) {
        const dab_service_t *svc = &ens->services[i];
        if (!is_audio(svc))
            continue;
        audio++;
        if (!svc->label[0] || ens->bitrate[svc->subch] == 0)
            return false;
    }
    return audio > 0;
}

static int lower(int c)
{
    return (c >= 'A' && c <= 'Z') ? c + 32 : c;
}

static int label_cmp(const dab_service_t *a, const dab_service_t *b)
{
    const unsigned char *x = (const unsigned char *)a->label, *y = (const unsigned char *)b->label;
    while (*x && lower(*x) == lower(*y)) {
        x++;
        y++;
    }
    return lower(*x) - lower(*y);
}

int dab_fic_audio_services(const dab_ensemble_t *ens, const dab_service_t **out, int max)
{
    int n = 0;
    for (int i = 0; i < ens->n_services && n < max; i++) {
        const dab_service_t *svc = &ens->services[i];
        if (!is_audio(svc))
            continue;
        /* tri par insertion (quelques dizaines de services au plus) */
        int j = n++;
        while (j > 0 && label_cmp(out[j - 1], svc) > 0) {
            out[j] = out[j - 1];
            j--;
        }
        out[j] = svc;
    }
    return n;
}
