#include "wradio.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

const char *const wradio_hosts[WRADIO_HOSTS] = {
    "all.api.radio-browser.info",
    "de1.api.radio-browser.info",
    "fi1.api.radio-browser.info",
    "de2.api.radio-browser.info",
};

/* ---------------------------------------------------------------- demande */

/* Ajoute `s` à l'adresse, les signes réservés en « %XX » */
static bool enc(char *buf, size_t size, size_t *n, const char *s, size_t len)
{
    static const char hex[] = "0123456789ABCDEF";
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                     c == '.' || c == '~';
        if (*n + (plain ? 1u : 3u) >= size)
            return false;
        if (plain) {
            buf[(*n)++] = (char)c;
        } else {
            buf[(*n)++] = '%';
            buf[(*n)++] = hex[c >> 4];
            buf[(*n)++] = hex[c & 15];
        }
    }
    buf[*n] = 0;
    return true;
}

static bool add(char *buf, size_t size, size_t *n, const char *s)
{
    size_t len = strlen(s);
    if (*n + len >= size)
        return false;
    memcpy(buf + *n, s, len + 1);
    *n += len;
    return true;
}

bool wradio_search_path(char *buf, size_t size, const char *words, const char *country)
{
    char head[96];
    size_t n = 0;
    if (!words)
        words = "";
    if (!country)
        country = "";
    while (*words == ' ')
        words++;
    size_t wl = strlen(words);
    while (wl && words[wl - 1] == ' ')
        wl--;
    bool cc = strlen(country) == 2 && ((country[0] | 32) >= 'a' && (country[0] | 32) <= 'z') &&
              ((country[1] | 32) >= 'a' && (country[1] | 32) <= 'z');
    if (!wl && !cc)
        return false;
    snprintf(head, sizeof head, "/json/stations/search?hidebroken=true&order=clickcount&reverse=true&limit=%d", WRADIO_ASK);
    if (!size || !add(buf, size, &n, head))
        return false;
    if (wl && (!add(buf, size, &n, "&name=") || !enc(buf, size, &n, words, wl)))
        return false;
    if (!wl && cc) {
        char c[3] = {(char)(country[0] & ~32), (char)(country[1] & ~32), 0};
        if (!add(buf, size, &n, "&countrycode=") || !add(buf, size, &n, c))
            return false;
    }
    return true;
}

/* ---------------------------------------------------------------- texte */

/* Longueur de la séquence UTF-8 qui commence en `s`, 0 si elle est mal formée ou coupée */
static size_t utf8_len(const unsigned char *s, size_t left)
{
    size_t len = s[0] < 0x80 ? 1 : s[0] >= 0xF0 && s[0] < 0xF8 ? 4 : s[0] >= 0xE0 ? 3 : s[0] >= 0xC2 ? 2 : 0;
    if (!len || len > left || s[0] >= 0xF8)
        return 0;
    for (size_t i = 1; i < len; i++)
        if ((s[i] & 0xC0) != 0x80)
            return 0;
    return len;
}

static uint32_t utf8_code(const unsigned char *s, size_t len)
{
    if (len == 1)
        return s[0];
    uint32_t c = s[0] & (0xFFu >> (len + 1));
    for (size_t i = 1; i < len; i++)
        c = c << 6 | (s[i] & 0x3Fu);
    return c;
}

/* Nettoie un nom ou un titre : espaces et signes de commande ramenés à une espace, pictogrammes
 * retirés (les polices du poste ne les ont pas), séquences mal formées sautées, jamais de caractère
 * coupé en deux. `src` n'a pas besoin d'un zéro final. */
static void clean(char *dst, size_t size, const char *src, size_t len)
{
    const unsigned char *s = (const unsigned char *)src;
    size_t n = 0;
    for (size_t i = 0; i < len;) {
        size_t k = utf8_len(s + i, len - i);
        if (!k) {
            i++;
            continue;
        }
        uint32_t c = utf8_code(s + i, k);
        bool space = c <= ' ' || c == 127 || c == 0xA0 || (c >= 0x2000 && c <= 0x200A) || c == 0x202F || c == 0x3000;
        /* pictogrammes, flèches, symboles et marques invisibles qui les accompagnent */
        bool drop = c >= 0x1F000 || (c >= 0x2190 && c <= 0x2BFF) || (c >= 0xFE00 && c <= 0xFE0F) || c == 0x200B ||
                    c == 0x200C || c == 0x200D || c == 0xFEFF || (c >= 0xE000 && c <= 0xF8FF) || (c >= 0x80 && c < 0xA0);
        if (space) {
            if (n && dst[n - 1] != ' ' && n + 1 < size)
                dst[n++] = ' ';
        } else if (!drop) {
            if (n + k >= size)
                break;
            memcpy(dst + n, s + i, k);
            n += k;
        }
        i += k;
    }
    while (n && dst[n - 1] == ' ')
        n--;
    if (size)
        dst[n] = 0;
}

/* ---------------------------------------------------------------- réponse de l'annuaire */

static size_t put_utf8(char *out, size_t size, size_t n, uint32_t c)
{
    unsigned char b[4];
    size_t k;
    if (c < 0x80) {
        b[0] = (unsigned char)c;
        k = 1;
    } else if (c < 0x800) {
        b[0] = (unsigned char)(0xC0 | c >> 6);
        b[1] = (unsigned char)(0x80 | (c & 0x3F));
        k = 2;
    } else if (c < 0x10000) {
        b[0] = (unsigned char)(0xE0 | c >> 12);
        b[1] = (unsigned char)(0x80 | (c >> 6 & 0x3F));
        b[2] = (unsigned char)(0x80 | (c & 0x3F));
        k = 3;
    } else {
        b[0] = (unsigned char)(0xF0 | c >> 18);
        b[1] = (unsigned char)(0x80 | (c >> 12 & 0x3F));
        b[2] = (unsigned char)(0x80 | (c >> 6 & 0x3F));
        b[3] = (unsigned char)(0x80 | (c & 0x3F));
        k = 4;
    }
    if (out && n + k < size)
        memcpy(out + n, b, k);
    return n + k;
}

static int hex4(const char *s, const char *end)
{
    int v = 0;
    if (end - s < 4)
        return -1;
    for (int i = 0; i < 4; i++) {
        char c = s[i];
        int d = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1;
        if (d < 0)
            return -1;
        v = v << 4 | d;
    }
    return v;
}

/* Lit la chaîne JSON qui suit le guillemet ouvrant `s`. Écrit dans `out` (s'il n'est pas NULL) ce
 * qui tient, sans couper un caractère ; `*len` reçoit la longueur écrite. Retourne la position
 * après le guillemet fermant, NULL si la chaîne est mal formée. */
static const char *str_read(const char *s, const char *end, char *out, size_t size, size_t *len)
{
    size_t n = 0, kept = 0;
    while (s < end && *s != '"') {
        uint32_t c = (unsigned char)*s++;
        size_t before = n;
        if (c != '\\') {
            if (out && n + 1 < size)
                out[n] = (char)c;
            n++;
            /* un caractère de plusieurs octets passe en entier ou pas du tout */
            if (c < 0x80 || (c & 0xC0) == 0xC0) {
                if (before < size)
                    kept = before;
            }
            continue;
        }
        if (s >= end)
            return NULL;
        char e = *s++;
        switch (e) {
        case 'n': c = '\n'; break;
        case 't': c = '\t'; break;
        case 'r': c = '\r'; break;
        case 'b': c = '\b'; break;
        case 'f': c = '\f'; break;
        case 'u': {
            int v = hex4(s, end);
            if (v < 0)
                return NULL;
            s += 4;
            c = (uint32_t)v;
            if (c >= 0xD800 && c < 0xDC00 && end - s >= 6 && s[0] == '\\' && s[1] == 'u') {
                int lo = hex4(s + 2, end);
                if (lo >= 0xDC00 && lo < 0xE000) {
                    c = 0x10000 + ((c - 0xD800) << 10) + (uint32_t)(lo - 0xDC00);
                    s += 6;
                }
            }
            if (c >= 0xD800 && c < 0xE000)
                c = 0xFFFD;         /* moitié de paire isolée */
            break;
        }
        default: c = (unsigned char)e; break;      /* « \" », « \\ », « \/ » */
        }
        kept = before < size ? before : kept;
        n = put_utf8(out, size, n, c);
    }
    if (s >= end)
        return NULL;
    if (out && size) {
        /* tronquée : on revient au début du dernier caractère entier */
        size_t stop = n < size ? n : kept;
        if (n >= size) {
            stop = size - 1;
            while (stop && ((unsigned char)out[stop] & 0xC0) == 0x80)
                stop--;
            /* out[stop] commence un caractère : il n'est gardé que s'il tient en entier */
            size_t k = utf8_len((const unsigned char *)out + stop, size - 1 - stop);
            if (k)
                stop += k;
        }
        out[stop] = 0;
        n = stop;
    }
    if (len)
        *len = n;
    return s + 1;
}

static const char *skip_ws(const char *s, const char *end)
{
    while (s < end && (*s == ' ' || *s == '\n' || *s == '\r' || *s == '\t'))
        s++;
    return s;
}

/* Passe une valeur qui n'est pas une chaîne : nombre, mot, ou objet et tableau imbriqués */
static const char *skip_value(const char *s, const char *end)
{
    int depth = 0;
    while (s < end) {
        char c = *s;
        if (c == '"') {
            s = str_read(s + 1, end, NULL, 0, NULL);
            if (!s)
                return NULL;
            continue;
        }
        if (c == '{' || c == '[')
            depth++;
        else if (c == '}' || c == ']') {
            if (!depth)
                return s;
            depth--;
        } else if (c == ',' && !depth)
            return s;
        s++;
    }
    return NULL;
}

typedef struct {
    char name[200], url[WRADIO_URL_MAX + 8], url2[WRADIO_URL_MAX + 8], codec[16], cc[8];
    size_t url_len, url2_len;
    long bitrate, hls;
} raw_t;

/* Lit la description d'une station : un objet à plat, « "clé": valeur » */
static bool raw_read(const char *s, const char *end, raw_t *r)
{
    memset(r, 0, sizeof *r);
    s = skip_ws(s, end);
    if (s >= end || *s != '{')
        return false;
    s++;
    for (;;) {
        char key[24];
        s = skip_ws(s, end);
        if (s < end && *s == '}')
            return true;
        if (s >= end || *s != '"')
            return false;
        s = str_read(s + 1, end, key, sizeof key, NULL);
        if (!s)
            return false;
        s = skip_ws(s, end);
        if (s >= end || *s != ':')
            return false;
        s = skip_ws(s + 1, end);
        if (s >= end)
            return false;
        if (*s == '"') {
            char *out = NULL;
            size_t size = 0, *len = NULL;
            if (!strcmp(key, "name"))
                out = r->name, size = sizeof r->name;
            else if (!strcmp(key, "url_resolved"))
                out = r->url, size = sizeof r->url, len = &r->url_len;
            else if (!strcmp(key, "url"))
                out = r->url2, size = sizeof r->url2, len = &r->url2_len;
            else if (!strcmp(key, "codec"))
                out = r->codec, size = sizeof r->codec;
            else if (!strcmp(key, "countrycode"))
                out = r->cc, size = sizeof r->cc;
            /* la longueur vraie, même si elle ne tient pas : une adresse coupée ne sert à rien */
            size_t full = 0;
            const char *next = str_read(s + 1, end, NULL, 0, &full);
            if (!next)
                return false;
            if (out)
                str_read(s + 1, end, out, size, NULL);
            if (len)
                *len = full;
            s = next;
        } else {
            const char *next = skip_value(s, end);
            if (!next)
                return false;
            if (!strcmp(key, "bitrate"))
                r->bitrate = strtol(s, NULL, 10);
            else if (!strcmp(key, "hls"))
                r->hls = strtol(s, NULL, 10);
            s = next;
        }
        s = skip_ws(s, end);
        if (s < end && *s == ',')
            s++;
        else if (s >= end || *s != '}')
            return false;
    }
}

static bool url_ok(const char *u, size_t full)
{
    if (!full || full >= WRADIO_URL_MAX || strlen(u) != full)
        return false;
    if (strncmp(u, "http://", 7) && strncmp(u, "https://", 8))
        return false;
    for (const unsigned char *c = (const unsigned char *)u; *c; c++)
        if (*c <= ' ' || *c >= 127)
            return false;           /* une espace ou une tabulation casserait la ligne de liste */
    return true;
}

static uint32_t fnv(const char *s)
{
    uint32_t h = 2166136261u;
    for (; *s; s++)
        h = (h ^ (unsigned char)*s) * 16777619u;
    return h ? h : 1;
}

static void station_done(wradio_parse_t *p, wradio_station_cb cb, void *ctx)
{
    static raw_t r;                 /* hors de la pile : une seule tâche lit l'annuaire */
    wradio_station_t st;
    if (p->over || !raw_read(p->obj, p->obj + p->len, &r)) {
        p->unplayable++;            /* description démesurée ou illisible */
        return;
    }
    memset(&st, 0, sizeof st);
    clean(st.name, sizeof st.name, r.name, strlen(r.name));
    const char *url = r.url;
    size_t full = r.url_len;
    if (!full) {                    /* pas d'adresse vérifiée par l'annuaire : celle qu'on lui a donnée */
        url = r.url2;
        full = r.url2_len;
    }
    if (!st.name[0] || !full)
        return;                     /* entrée vide : ni rendue ni comptée */
    if (!strcasecmp(r.codec, "MP3"))
        st.codec = 'M';
    else if (!strcasecmp(r.codec, "AAC") || !strcasecmp(r.codec, "AAC+"))
        st.codec = 'A';
    if (!st.codec || r.hls || !url_ok(url, full)) {
        p->unplayable++;
        return;
    }
    uint32_t h = fnv(url);
    for (int i = 0; i < p->found; i++)
        if (p->seen[i] == h)
            return;                 /* la même adresse sous deux noms */
    if (p->found >= WRADIO_FIND_MAX) {
        p->more = true;
        return;
    }
    p->seen[p->found++] = h;
    strcpy(st.url, url);
    if (strlen(r.cc) == 2) {
        st.country[0] = (char)(r.cc[0] & ~32);
        st.country[1] = (char)(r.cc[1] & ~32);
    }
    st.kbps = r.bitrate > 0 && r.bitrate < 10000 ? (uint16_t)r.bitrate : 0;
    cb(ctx, &st);
}

void wradio_parse_init(wradio_parse_t *p)
{
    memset(p, 0, sizeof *p);
}

bool wradio_parse_feed(wradio_parse_t *p, const char *data, size_t n, wradio_station_cb cb, void *ctx)
{
    for (size_t i = 0; i < n && !p->bad && !p->more && !p->closed; i++) {
        char c = data[i];
        bool inside = p->depth >= 2;        /* dans la description d'une station */
        if (p->in_str) {
            if (p->esc)
                p->esc = false;
            else if (c == '\\')
                p->esc = true;
            else if (c == '"')
                p->in_str = false;
        } else if (c == '"') {
            if (p->depth < 2)
                p->bad = true;              /* une chaîne hors d'une station : ce n'est pas la liste */
            p->in_str = true;
        } else if (c == '{' || c == '[') {
            if ((p->depth == 0 && c != '[') || (p->depth == 1 && c != '{'))
                p->bad = true;              /* un objet à la place de la liste : l'annuaire dit une erreur */
            if (p->depth == 1) {
                p->len = 0;
                p->over = false;
                inside = true;
            }
            p->depth++;
        } else if (c == '}' || c == ']') {
            p->depth--;
            if (p->depth < 0) {
                p->bad = true;
            } else if (p->depth == 1) {
                if (p->len + 1 < sizeof p->obj)
                    p->obj[p->len++] = c;
                else
                    p->over = true;
                station_done(p, cb, ctx);
                inside = false;
            } else if (p->depth == 0) {
                p->closed = true;
            }
        } else if (p->depth == 0 && c != ' ' && c != '\n' && c != '\r' && c != '\t') {
            p->bad = true;                  /* du texte avant la liste : une page d'erreur */
        }
        if (inside && p->depth >= 2) {
            if (p->len + 1 < sizeof p->obj)
                p->obj[p->len++] = c;
            else
                p->over = true;
        }
    }
    return !p->bad && !p->more && !p->closed;
}

size_t wradio_line(char *buf, size_t size, const wradio_station_t *st)
{
    int n = snprintf(buf, size, "W\t%c\t%u\t%s\t%s\t%s\n", st->codec == 'A' ? 'A' : 'M', (unsigned)st->kbps, st->country,
                     st->name, st->url);
    return n > 0 && (size_t)n < size ? (size_t)n : 0;
}

/* ---------------------------------------------------------------- flux en direct */

static bool has(const char *type, const char *word)
{
    size_t n = strlen(word);
    for (; *type; type++)
        if (!strncasecmp(type, word, n))
            return true;
    return false;
}

wradio_kind_t wradio_kind_of_type(const char *t)
{
    if (!t || !t[0])
        return WRADIO_UNKNOWN;
    if (has(t, "mpegurl") || has(t, "scpls") || has(t, "pls+xml") || has(t, "xspf"))
        return WRADIO_LIST;
    if (has(t, "audio/aac") || has(t, "audio/x-aac") || has(t, "audio/aacp") || has(t, "audio/x-hx-aac-adts"))
        return WRADIO_AAC;
    if (has(t, "audio/mpeg") || has(t, "audio/mp3") || has(t, "audio/x-mpeg") || has(t, "audio/x-mp3"))
        return WRADIO_MP3;
    if (has(t, "octet-stream") || has(t, "audio/x-unknown") || has(t, "binary"))
        return WRADIO_UNKNOWN;
    return WRADIO_OTHER;            /* Ogg, Opus, FLAC, MP4, page web */
}

/* Longueur de la trame MP3 (couche III) dont l'en-tête est en `h`, 0 si ce n'en est pas un */
static uint32_t mp3_frame(const uint8_t *h, uint32_t *rate, uint32_t *hz)
{
    static const uint16_t v1[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
    static const uint16_t v2[16] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};
    static const uint16_t base[3] = {44100, 48000, 32000};
    if (h[0] != 0xFF || (h[1] & 0xE6) != 0xE2)
        return 0;
    int version = h[1] >> 3 & 3, bi = h[2] >> 4, si = h[2] >> 2 & 3;
    if (version == 1 || bi == 0 || bi == 15 || si == 3)
        return 0;
    uint32_t kbps = (version == 3 ? v1 : v2)[bi];
    uint32_t sr = base[si] >> (version == 3 ? 0 : version == 2 ? 1 : 2);
    *rate = kbps * 125u;
    *hz = sr;
    return (version == 3 ? 144000u : 72000u) * kbps / sr + (h[2] >> 1 & 1u);
}

/* Trame MPEG de couche II (« MP2 ») : le lecteur de la radio ne décode que la couche III. Servie
 * sous le même type « audio/mpeg », elle passerait pour du MP3 et ne ferait jamais de son. La couche
 * I, que plus personne ne diffuse, n'est pas cherchée : son en-tête ressemble trop à une suite
 * d'octets à 0xFF. */
static uint32_t mp2_frame(const uint8_t *h, uint32_t *hz)
{
    static const uint16_t v1[16] = {0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 0};
    static const uint16_t v2[16] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};
    static const uint16_t base[3] = {44100, 48000, 32000};
    if (h[0] != 0xFF || (h[1] & 0xE6) != 0xE4)
        return 0;
    int version = h[1] >> 3 & 3, bi = h[2] >> 4, si = h[2] >> 2 & 3;
    if (version == 1 || bi == 0 || bi == 15 || si == 3)
        return 0;
    uint32_t sr = base[si] >> (version == 3 ? 0 : version == 2 ? 1 : 2);
    *hz = sr;
    return 144000u * (version == 3 ? v1 : v2)[bi] / sr + (h[2] >> 1 & 1u);
}

static const uint32_t adts_hz[16] = {96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350};

static uint32_t adts_frame(const uint8_t *p, uint32_t *hz)
{
    if (p[0] != 0xFF || (p[1] & 0xF6) != 0xF0)
        return 0;
    uint32_t sr = adts_hz[p[2] >> 2 & 15];
    uint32_t len = (uint32_t)(p[3] & 3u) << 11 | (uint32_t)p[4] << 3 | p[5] >> 5;
    if (!sr || len <= 7)
        return 0;
    *hz = sr;
    return len;
}

static bool starts(const uint8_t *p, size_t n, const char *word)
{
    size_t k = strlen(word);
    return n >= k && !strncasecmp((const char *)p, word, k);
}

wradio_kind_t wradio_sniff(const uint8_t *p, size_t n, uint32_t *rate)
{
    *rate = 0;
    size_t lead = 0;
    if (n >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF)
        lead = 3;                   /* marque d'ordre des octets d'un fichier texte */
    while (lead < n && (p[lead] == ' ' || p[lead] == '\r' || p[lead] == '\n' || p[lead] == '\t'))
        lead++;
    if (starts(p + lead, n - lead, "#EXTM3U") || starts(p + lead, n - lead, "#EXTINF") || starts(p + lead, n - lead, "[playlist]"))
        return WRADIO_LIST;
    if (starts(p, n, "OggS") || starts(p, n, "fLaC") || starts(p + lead, n - lead, "<") || (n >= 8 && !memcmp(p + 4, "ftyp", 4)))
        return WRADIO_OTHER;
    /* Trois trames qui se suivent, de la même fréquence : deux octets de synchronisation seuls ne
     * prouvent rien, le son compressé en contient çà et là. Le flux ne commence pas forcément sur
     * une trame. */
    for (size_t at = 0; at + 7 <= n; at++) {
        if (p[at] != 0xFF)
            continue;
        uint32_t r0 = 0, hz0 = 0, len = mp3_frame(p + at, &r0, &hz0);
        if (len) {
            size_t pos = at + len;
            int ok = 1;
            for (; ok < 3 && pos + 4 <= n; ok++) {
                uint32_t r = 0, hz = 0, l = mp3_frame(p + pos, &r, &hz);
                if (!l || hz != hz0)
                    break;
                pos += l;
            }
            if (ok == 3) {
                *rate = r0;
                return WRADIO_MP3;
            }
            continue;
        }
        len = mp2_frame(p + at, &hz0);
        if (len) {
            /* trois trames qui s'enchaînent, du même débit comme en donne un direct */
            size_t pos = at + len;
            int ok = 1;
            for (; ok < 3 && pos + 4 <= n; ok++) {
                uint32_t hz = 0, l = mp2_frame(p + pos, &hz);
                if (!l || p[pos + 1] != p[at + 1] || (p[pos + 2] & 0xFC) != (p[at + 2] & 0xFC))
                    break;
                pos += l;
            }
            if (ok == 3)
                return WRADIO_OTHER;
            continue;
        }
        len = adts_frame(p + at, &hz0);
        if (len) {
            size_t pos = at + len;
            uint32_t bytes = len;
            int ok = 1;
            for (; pos + 7 <= n; ok++) {
                uint32_t hz = 0, l = adts_frame(p + pos, &hz);
                if (!l || hz != hz0)
                    break;
                pos += l;
                bytes += l;
            }
            if (ok >= 3) {
                /* une trame porte 1024 échantillons à la fréquence de son en-tête */
                *rate = (uint32_t)((uint64_t)bytes * hz0 / ((uint32_t)ok * 1024u));
                return WRADIO_AAC;
            }
        }
    }
    return WRADIO_UNKNOWN;
}

/* ---------------------------------------------------------------- titres glissés dans le flux */

void wradio_icy_init(wradio_icy_t *s, uint32_t metaint)
{
    memset(s, 0, sizeof *s);
    /* un intervalle déraisonnable : on fait comme si le serveur n'en envoyait pas, le son ne
     * serait sinon haché par des textes qui n'existent pas */
    if (metaint >= 256 && metaint <= 1024u * 1024u)
        s->metaint = s->left = metaint;
}

static bool is_utf8(const char *s, size_t n)
{
    for (size_t i = 0; i < n;) {
        size_t k = utf8_len((const unsigned char *)s + i, n - i);
        if (!k)
            return false;
        i += k;
    }
    return true;
}

static void icy_text(wradio_icy_t *s)
{
    static const char key[] = "StreamTitle='";
    char wide[sizeof s->meta * 2], title[WRADIO_TITLE_MAX];
    s->meta[s->meta_len] = 0;
    const char *a = strstr(s->meta, key);
    if (!a)
        return;
    a += sizeof key - 1;
    /* le titre peut contenir une apostrophe : il finit à « '; », devant le champ suivant ou à la fin */
    const char *b = strstr(a, "';StreamUrl=");
    if (!b) {
        const char *q = a;
        while ((q = strstr(q, "';")) != NULL) {
            b = q;
            q += 2;
        }
    }
    if (!b)
        return;
    size_t n = (size_t)(b - a);
    if (!is_utf8(a, n)) {
        /* Latin-1, le codage d'origine de ces textes */
        size_t k = 0;
        for (size_t i = 0; i < n; i++)
            k = put_utf8(wide, sizeof wide, k, (unsigned char)a[i]);
        a = wide;
        n = k;
    }
    clean(title, sizeof title, a, n);
    if (strcmp(title, s->title)) {
        strcpy(s->title, title);
        s->changed = true;
    }
}

size_t wradio_icy_feed(wradio_icy_t *s, uint8_t *data, size_t n)
{
    if (!s->metaint)
        return n;
    size_t out = 0;
    for (size_t i = 0; i < n;) {
        if (s->left) {
            size_t k = n - i < s->left ? n - i : s->left;
            if (out != i)
                memmove(data + out, data + i, k);
            out += k;
            i += k;
            s->left -= (uint32_t)k;
        } else if (!s->in_meta) {
            s->meta_left = (uint16_t)(data[i++] * 16u);
            s->meta_len = 0;
            if (s->meta_left)
                s->in_meta = true;
            else
                s->left = s->metaint;       /* rien de nouveau : le titre précédent vaut toujours */
        } else {
            size_t k = n - i < s->meta_left ? n - i : s->meta_left;
            size_t room = sizeof s->meta - 1 - s->meta_len, keep = k < room ? k : room;
            memcpy(s->meta + s->meta_len, data + i, keep);
            s->meta_len = (uint16_t)(s->meta_len + keep);
            i += k;
            s->meta_left = (uint16_t)(s->meta_left - k);
            if (!s->meta_left) {
                icy_text(s);
                s->in_meta = false;
                s->left = s->metaint;
            }
        }
    }
    return out;
}
