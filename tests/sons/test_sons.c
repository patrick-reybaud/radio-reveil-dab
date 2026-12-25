/* Sons de l'utilisateur, essayés sur Mac.
 *
 * D'un côté le vrai code de la radio (firmware/App/audio/sons.c : rangement dans la flash externe,
 * réception, lecture MP3, voix de sonnerie), de l'autre la vraie logique du module
 * (esp32/main/sonscat.c : nom des fichiers, liste pour la page, phrases des refus). Entre les deux,
 * une liaison qui a les limites de la vraie : 47 caractères par message, une file de 8, des paquets
 * de 960 octets acceptés seulement à la position attendue. Dessous, une flash externe simulée qui
 * se comporte comme la vraie (effacement par blocs, écriture qui ne fait que baisser des bits) et
 * que l'on peut mettre en panne.
 *
 * Ce qui est vérifié : un MP3 déposé se retrouve dans la liste, se joue à la bonne hauteur quelle
 * que soit sa fréquence d'échantillonnage, et reprend au début ; tout ce qui n'est pas un MP3 sain
 * est refusé sans rien laisser ; une panne ou une coupure ne laisse jamais un fichier à moitié là ;
 * un son absent ou illisible est remplacé par la cloche : un réveil sonne toujours.
 */
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "btlink_proto.h"
#include "extflash.h"
#include "sons.h"
#include "sonscat.h"

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wshadow"
#include "minimp3.h"
#pragma GCC diagnostic pop

int banc_traces;
static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); fails++; } } while (0)

/* ---------------------------------------------------------------- temps */

static uint32_t now_ms = 1000;
uint32_t platform_millis(void) { return now_ms; }

/* ---------------------------------------------------------------- flash externe simulée */

#define FLASH_SIZE (128u * 1024u * 1024u)
#define BLK 0x20000u
static uint8_t *blocks[FLASH_SIZE / BLK];
static bool flash_dead;             /* ne répond plus du tout */
static int fail_write_in = -1;      /* la n-ième écriture à venir échoue ; -1 : aucune */
static bool flip_on_write;          /* un octet écrit de travers, sans que la flash le dise */
static uint32_t wrap_mask;          /* adresses repliées (puces en adresses courtes) ; 0 : non */
static int busy_reads;              /* lectures « flash occupée » à rendre aux essais sans attente */
static unsigned erases, writes;

static uint8_t *blk(uint32_t addr, bool make)
{
    uint8_t **b = &blocks[addr / BLK];
    if (!*b && make) {
        *b = malloc(BLK);
        memset(*b, 0xFF, BLK);
    }
    return *b;
}

static uint32_t fold(uint32_t addr)
{
    return wrap_mask ? addr & wrap_mask : addr;
}

bool extflash_open(void) { return !flash_dead; }

bool extflash_read(uint32_t addr, void *buf, uint32_t n)
{
    if (flash_dead || addr > FLASH_SIZE || n > FLASH_SIZE - addr)
        return false;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t a = fold(addr + i);
        const uint8_t *b = blk(a, false);
        ((uint8_t *)buf)[i] = b ? b[a % BLK] : 0xFF;
    }
    return true;
}

int extflash_read_try(uint32_t addr, void *buf, uint32_t n, uint32_t wait_ms)
{
    (void)wait_ms;
    if (busy_reads > 0) {
        busy_reads--;
        return -1;
    }
    return extflash_read(addr, buf, n) ? 1 : 0;
}

bool extflash_write(uint32_t addr, const void *buf, uint32_t n)
{
    CHECK(!(n & 1u) && !(addr & 1u));       /* deux puces en parallèle : adresses et longueurs paires */
    writes++;
    if (flash_dead || addr > FLASH_SIZE || n > FLASH_SIZE - addr)
        return false;
    if (fail_write_in >= 0 && fail_write_in-- == 0)
        return false;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t a = fold(addr + i);
        blk(a, true)[a % BLK] &= ((const uint8_t *)buf)[i];
    }
    if (flip_on_write && n > 8) {
        uint32_t a = fold(addr + 5);
        blk(a, true)[a % BLK] ^= 0x10;
        flip_on_write = false;
    }
    return true;
}

bool extflash_erase(uint32_t addr, extflash_erase_t size)
{
    uint32_t n = size == EXTFLASH_ERASE_8K ? 0x2000u : BLK;
    erases++;
    if (flash_dead || addr > FLASH_SIZE - n)
        return false;
    addr = fold(addr) & ~(n - 1u);
    memset(blk(addr, true) + addr % BLK, 0xFF, n);
    return true;
}

void extflash_read_id(uint8_t id[6]) { memset(id, 0, 6); }

static void flash_reset(void)
{
    for (unsigned i = 0; i < FLASH_SIZE / BLK; i++) {
        free(blocks[i]);
        blocks[i] = NULL;
    }
    flash_dead = flip_on_write = false;
    fail_write_in = -1;
    wrap_mask = 0;
    busy_reads = 0;
}

/* ---------------------------------------------------------------- liaison simulée */

/* Radio → module : la file de la vraie liaison, 8 messages de 47 caractères */
#define QUEUE 8
static char queue[QUEUE][BL_MSG_MAX];
static int q_len, q_room = QUEUE;
static bool too_long;

bool btlink_send(const char *text)
{
    if (strlen(text) >= BL_MSG_MAX)
        too_long = true;            /* la vraie liaison le couperait */
    if (q_len >= q_room)
        return false;
    snprintf(queue[q_len++], BL_MSG_MAX, "%s", text);
    return true;
}

/* Le module : ce que update.c fait des réponses de la radio */
static sonscat_t building, list;
static bool list_done;
static char file_reply[BL_MSG_MAX];     /* dernier « FILE … » de la radio */
static int del_ok = -1, del_err = -1;

/* Un échange : la radio fait son tour, un message passe */
static void exchange(void)
{
    sons_poll();
    if (!q_len)
        return;
    char m[BL_MSG_MAX];
    memcpy(m, queue[0], sizeof m);
    memmove(queue[0], queue[1], sizeof queue[0] * (size_t)(QUEUE - 1));
    q_len--;
    if (banc_traces)
        printf("    radio → module : %s\n", m);
    if (!strncmp(m, "FILE ", 5)) {
        snprintf(file_reply, sizeof file_reply, "%s", m);
        return;
    }
    int slot = -1;
    switch (sonscat_command(&building, m, &slot)) {
    case SONSCAT_LIST_DONE:
        list = building;
        memset(&building, 0, sizeof building);
        list_done = true;
        break;
    case SONSCAT_DEL_OK:
        del_ok = slot;
        break;
    case SONSCAT_DEL_ERR:
        del_err = slot;
        break;
    default:
        break;
    }
}

static void pump(int n)
{
    for (int i = 0; i < n; i++)
        exchange();
}

/* Module → radio */
static bool tell(const char *fmt, ...)
{
    char m[96];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(m, sizeof m, fmt, ap);
    va_end(ap);
    CHECK(strlen(m) < BL_MSG_MAX);
    if (banc_traces)
        printf("    module → radio : %s\n", m);
    return sons_message(m);
}

/* Demande la liste, comme la page : true si la radio a répondu */
static bool ask_list(void)
{
    list_done = false;
    tell("SON ?");
    pump(SONS_MAX + 4);
    return list_done;
}

/* ---------------------------------------------------------------- fichiers d'essai */

typedef struct {
    uint8_t *data;
    uint32_t size;
} blob_t;

static blob_t load(const char *name)
{
    char path[256];
    snprintf(path, sizeof path, "sons/%s", name);
    FILE *f = fopen(path, "rb");
    blob_t b = {0};
    if (!f) {
        printf("fichier d'essai absent : %s\n", path);
        exit(2);
    }
    fseek(f, 0, SEEK_END);
    b.size = (uint32_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    b.data = malloc(b.size + 4);
    if (fread(b.data, 1, b.size, f) != b.size)
        exit(2);
    fclose(f);
    return b;
}

/* Le même son répété jusqu'à faire `size` octets : un grand fichier, toujours un MP3 sain */
static blob_t repeat(blob_t one, uint32_t size)
{
    blob_t b = {malloc(size + 4), size};
    for (uint32_t off = 0; off < size; off += one.size)
        memcpy(b.data + off, one.data, size - off < one.size ? size - off : one.size);
    return b;
}

/* Dépose un fichier comme le fait update.c : nom nettoyé par le module, annonce, contenu par paquets
 * de 960 octets à la position que la radio attend, fin avec le CRC. Retourne la réponse finale de la
 * radio, sans « FILE » : « OK », ou « ERR <cause> ». `crc_xor` fausse le CRC annoncé. */
static const char *put_as(const char *filename, blob_t b, uint32_t announced, uint32_t crc_xor)
{
    static char answer[BL_MSG_MAX];
    char name[SONSCAT_NAME];
    sonscat_clean_name(filename, name);
    file_reply[0] = 0;
    tell("SON NOM %s", name);
    tell("FILE SON %lu", (unsigned long)announced);
    pump(3);
    if (strcmp(file_reply, "FILE GO")) {
        snprintf(answer, sizeof answer, "%s", file_reply[0] ? file_reply + 5 : "(rien)");
        return answer;
    }
    file_reply[0] = 0;
    uint8_t pkt[BL_PCM_BYTES];
    while (sons_rx_active() && sons_rx_offset() < announced && sons_rx_offset() < b.size) {
        uint32_t off = sons_rx_offset(), n = b.size - off < BL_PCM_BYTES ? b.size - off : BL_PCM_BYTES;
        memset(pkt, 0, sizeof pkt);
        memcpy(pkt, b.data + off, n);
        sons_rx_data(off, pkt, (n + 3u) & ~3u);     /* les paquets portent des mots de 4 octets */
        if (file_reply[0] || q_len)
            pump(2);
    }
    if (!file_reply[0]) {
        tell("FILE END %08lx", (unsigned long)(bl_crc32(0, b.data, b.size < announced ? b.size : announced) ^ crc_xor));
        pump(3);
    }
    snprintf(answer, sizeof answer, "%s", file_reply[0] ? file_reply + 5 : "(rien)");
    return answer;
}

static const char *put(const char *filename, blob_t b)
{
    return put_as(filename, b, b.size, 0);
}

/* ---------------------------------------------------------------- écoute */

/* Joue `ms` de la sonnerie `id` à 48 kHz et mesure ce qui sort : niveau efficace, et hauteur d'après
 * les passages par zéro de la voie gauche */
typedef struct {
    double rms, hz;
} heard_t;

static ring_voice_t voice;

static heard_t listen_more(uint32_t ms)
{
    static int16_t buf[480 * 2];
    static uint32_t gaps[20000];
    double sum = 0;
    uint32_t frames = 0, crossings = 0, last = 0, n_gaps = 0;
    int prev = 0;
    for (uint32_t done = 0; done < ms * 48u; done += 480) {
        memset(buf, 0, sizeof buf);
        ring_voice_render(&voice, buf, 480, 1.0f);
        for (int i = 0; i < 480; i++) {
            int v = buf[2 * i];
            sum += (double)v * v;
            /* montées par zéro seulement, et franches : le silence du début n'en donne pas */
            if (prev < -300 && v >= -300) {
                if (crossings++ && n_gaps < 20000)
                    gaps[n_gaps++] = frames - last;
                last = frames;
            }
            prev = v;
            frames++;
        }
    }
    /* Hauteur d'après la période la plus courante : ni le silence avant le premier son, ni celui que
     * laisse le fichier quand il reprend au début, ne faussent la mesure. Les périodes tombent sur
     * deux nombres entiers de trames voisins : on prend la moyenne de celles qui sont à une trame de
     * la médiane. */
    if (n_gaps < 8)
        return (heard_t){sqrt(sum / frames), 0};
    static uint32_t count[4096];
    memset(count, 0, sizeof count);
    for (uint32_t i = 0; i < n_gaps; i++)
        count[gaps[i] < 4096 ? gaps[i] : 4095]++;
    uint32_t median = 0, seen = 0;
    while (seen + count[median] <= n_gaps / 2)
        seen += count[median++];
    double total = 0, among = 0;
    for (uint32_t g = median ? median - 1 : 0; g <= median + 1 && g < 4096; g++) {
        total += (double)g * count[g];
        among += count[g];
    }
    return (heard_t){sqrt(sum / frames), 48000.0 * among / total};
}

static heard_t listen_to(uint8_t id, uint32_t ms)
{
    ring_voice_init(&voice, id, 48000);
    return listen_more(ms);
}

static bool near(double v, double want, double tol)
{
    return fabs(v - want) <= want * tol;
}

/* Numéro de sonnerie du fichier qui porte ce nom, 0 s'il n'y en a pas */
static uint8_t id_of(const char *name)
{
    for (int i = TONE_COUNT; i < ring_count(); i++)
        if (!strcmp(ring_name(ring_id_at(i)), name))
            return ring_id_at(i);
    return 0;
}

/* ---------------------------------------------------------------- essais */

static blob_t s440, s330, s550, s660;

static void fresh(void)
{
    flash_reset();
    q_len = 0;
    q_room = QUEUE;
    memset(&building, 0, sizeof building);
    memset(&list, 0, sizeof list);
    tell("FILE ABORT");
    sons_init();
    sons_take_deleted();
}

static void test_names(void)
{
    char out[SONSCAT_NAME], dec[128];
    sonscat_clean_name("Matin calme.mp3", out);
    CHECK(!strcmp(out, "Matin calme"));
    sonscat_clean_name("01_-_ma_chanson__finale.MP3", out);
    CHECK(!strcmp(out, "01 - ma chanson finale"));
    sonscat_clean_name("Réveil d'été à Noël.mp3", out);
    CHECK(!strcmp(out, "Réveil d'été à Noël"));
    /* trop long : coupé à 30 octets, jamais au milieu d'un caractère (« é » en prend deux) */
    sonscat_clean_name("ééééééééééééééééééééé.mp3", out);
    CHECK(strlen(out) == 30 && !strcmp(out, "ééééééééééééééé"));
    sonscat_clean_name("abcdefghijklmnopqrstuvwxyz012é4.mp3", out);
    CHECK(!strcmp(out, "abcdefghijklmnopqrstuvwxyz012"));
    /* ce que les polices de la radio n'ont pas : retiré ; il reste de quoi nommer */
    sonscat_clean_name("夜曲 Nocturne \xF0\x9F\x8E\xB5 (live).mp3", out);
    CHECK(!strcmp(out, "Nocturne (live)"));
    sonscat_clean_name("\xF0\x9F\x8E\xB5.mp3", out);
    CHECK(!strcmp(out, "Son"));
    sonscat_clean_name("", out);
    CHECK(!strcmp(out, "Son"));
    /* guillemets et barres ne passent pas tels quels : ils casseraient la page ou la liaison */
    sonscat_clean_name("a\"b\\c/d.mp3", out);
    CHECK(!strcmp(out, "a'b-c-d"));
    sonscat_clean_name("   .hidden", out);
    CHECK(out[0] != ' ' && out[0]);
    sonscat_clean_name("sans extension", out);
    CHECK(!strcmp(out, "sans extension"));
    sonscat_clean_name("v1.2 final.mp3", out);
    CHECK(!strcmp(out, "v1.2 final"));
    /* octets qui ne sont pas de l'UTF-8 */
    sonscat_clean_name("caf\xE9 cr\xC3.mp3", out);
    CHECK(!strcmp(out, "caf cr"));

    CHECK(sonscat_url_decode("R%C3%A9veil%20d%27%C3%A9t%C3%A9+2", dec, sizeof dec) == 17 && !strcmp(dec, "Réveil d'été 2"));
    CHECK(sonscat_url_decode("100%", dec, sizeof dec) == 4 && !strcmp(dec, "100%"));
    CHECK(sonscat_url_decode("a%00b%zz", dec, sizeof dec) && !strcmp(dec, "a%00b%zz"));
    char small[5];
    CHECK(sonscat_url_decode("abcdefgh", small, sizeof small) == 4 && !strcmp(small, "abcd"));

    CHECK(strstr(sonscat_error_text("plein"), "emplacements"));
    CHECK(strstr(sonscat_error_text("pas un MP3"), "MP3"));
    CHECK(strstr(sonscat_error_text("quelque chose de neuf"), "refusé"));
    CHECK(strstr(sonscat_error_text(""), "ne répond pas"));
}

static void test_empty(void)
{
    char json[2048];
    fresh();
    CHECK(sons_ready() && sons_count() == 0 && ring_count() == TONE_COUNT);
    CHECK(ask_list() && list.n == 0 && list.slots == SONS_MAX && list.max_bytes == SON_MAX_BYTES);
    sonscat_json(&list, true, json, sizeof json);
    CHECK(!strcmp(json, "{\"ok\":true,\"places\":8,\"max\":8388608,\"sons\":[]}"));
    sonscat_json(&list, false, json, sizeof json);
    CHECK(!strcmp(json, "{\"ok\":false}"));
    /* les sonneries du poste gardent leurs numéros et leurs noms */
    for (int i = 0; i < TONE_COUNT; i++)
        CHECK(ring_id_at(i) == i && ring_index_of((uint8_t)i) == i && !strcmp(ring_name((uint8_t)i), tone_name((uint8_t)i)));
    /* un numéro de fichier qui n'existe pas : première ligne de la liste, et la cloche à l'écoute */
    CHECK(ring_index_of(SON_TONE_BASE + 3) == 0 && !strcmp(ring_name(SON_TONE_BASE + 3), tone_name(TONE_BELL)));
    CHECK(listen_to(SON_TONE_BASE + 3, 300).rms > 200);
    CHECK(listen_to(200, 300).rms > 200);
}

static void test_store_and_play(void)
{
    char json[2048];
    fresh();
    CHECK(!strcmp(put("Matin calme.mp3", s440), "OK"));
    CHECK(!strcmp(put("réveil_d'été.mp3", s330), "OK"));
    CHECK(!strcmp(put("Cloches 48k.mp3", s550), "OK"));
    CHECK(!strcmp(put("petit 16k.mp3", s660), "OK"));
    CHECK(!too_long);
    CHECK(sons_count() == 4 && ring_count() == TONE_COUNT + 4);
    CHECK(ask_list() && list.n == 4);
    CHECK(sonscat_name_taken(&list, "Matin calme") && sonscat_name_taken(&list, "réveil d'été") && !sonscat_name_taken(&list, "matin calme"));
    sonscat_json(&list, true, json, sizeof json);
    CHECK(strstr(json, "{\"i\":0,\"octets\":16300,\"nom\":\"Matin calme\"}"));
    CHECK(strstr(json, "{\"i\":1,\"octets\":6269,\"nom\":\"réveil d'été\"}"));
    CHECK(list.it[2].size == s550.size && list.it[3].slot == 3);

    /* Chaque fichier sort à sa hauteur : c'est ce qui dit que sa fréquence d'échantillonnage est bien
     * ramenée à celle de la sortie. Écoute plus longue que le fichier : il reprend au début. */
    struct {
        const char *name;
        double hz;
        uint32_t ms;
    } all[] = {{"Matin calme", 440, 2000}, {"réveil d'été", 330, 1500}, {"Cloches 48k", 550, 1500}, {"petit 16k", 660, 1200}};
    for (unsigned i = 0; i < 4; i++) {
        uint8_t id = id_of(all[i].name);
        CHECK(id >= SON_TONE_BASE && ring_index_of(id) == TONE_COUNT + (int)i);
        heard_t h = listen_to(id, 800);
        if (banc_traces)
            printf("    « %s » : %.0f Hz, niveau %.0f\n", all[i].name, h.hz, h.rms);
        CHECK(voice.file);
        CHECK(h.rms > 1000 && near(h.hz, all[i].hz, 0.03));
        h = listen_more(3 * all[i].ms);         /* trois tours */
        if (banc_traces)
            printf("    … trois tours : %.1f Hz, niveau %.0f, fichier %d\n", h.hz, h.rms, voice.file);
        CHECK(voice.file && h.rms > 1000 && near(h.hz, all[i].hz, 0.04));
    }
    /* le fichier à étiquette ID3 commence après elle */
    CHECK(s550.data[0] == 'I');

    /* Redémarrage : tout est relu dans la flash */
    sons_init();
    CHECK(sons_count() == 4 && id_of("Cloches 48k") == SON_TONE_BASE + 2);
    CHECK(near(listen_to(SON_TONE_BASE, 500).hz, 440, 0.03));

    /* La flash occupée un instant (un effacement en cours) : du silence, pas un abandon */
    ring_voice_init(&voice, SON_TONE_BASE + 1, 48000);
    busy_reads = 3;
    heard_t h = listen_more(200);
    CHECK(voice.file && busy_reads == 0);
    h = listen_more(500);
    CHECK(voice.file && near(h.hz, 330, 0.04));
    /* … mais un son qui ne donne plus rien deux secondes durant cède la place à la cloche, quelle
     * qu'en soit la raison : un réveil ne reste pas muet */
    busy_reads = 1000000;
    h = listen_more(1500);
    CHECK(voice.file);
    h = listen_more(1500);
    CHECK(!voice.file && h.rms > 200);
    busy_reads = 0;
}

static void test_refusals(void)
{
    fresh();
    CHECK(!strcmp(put("Un.mp3", s440), "OK"));
    /* même nom */
    CHECK(!strcmp(put("Un.mp3", s330), "ERR nom deja pris"));
    /* tailles */
    blob_t tiny = {s440.data, 1000};
    CHECK(!strcmp(put("Petit.mp3", tiny), "ERR taille"));
    CHECK(!strcmp(put_as("Gros.mp3", s440, SON_MAX_BYTES + 4, 0), "ERR taille"));
    /* pas un MP3 : du bruit, du texte, un WAV */
    blob_t noise = {malloc(40000), 40000};
    uint32_t x = 12345;
    for (uint32_t i = 0; i < noise.size; i++) {
        x = x * 1664525u + 1013904223u;
        noise.data[i] = (uint8_t)(x >> 24);
    }
    CHECK(!strcmp(put("Bruit.mp3", noise), "ERR pas un MP3"));
    memset(noise.data, 'A', noise.size);
    CHECK(!strcmp(put("Texte.mp3", noise), "ERR pas un MP3"));
    memcpy(noise.data, "RIFF\x24\x9c\x00\x00WAVEfmt ", 16);
    CHECK(!strcmp(put("Onde.mp3", noise), "ERR pas un MP3"));
    /* une seule trame MP3 perdue dans du bruit ne suffit pas : il en faut trois de suite */
    memset(noise.data, 0x55, noise.size);
    memcpy(noise.data + 5000, s440.data, 208);
    CHECK(!strcmp(put("Faux.mp3", noise), "ERR pas un MP3"));
    /* mal arrivé */
    CHECK(!strcmp(put_as("Abîmé.mp3", s330, s330.size, 1), "ERR crc"));
    /* rien de tout cela n'a pris de place, et le premier est intact */
    CHECK(sons_count() == 1 && ask_list() && list.n == 1);
    CHECK(near(listen_to(id_of("Un"), 400).hz, 440, 0.03));
    /* un MP3 après beaucoup d'autre chose (étiquette sans en-tête ID3) : trouvé s'il n'est pas trop loin */
    blob_t late = {malloc(100000 + s440.size), 100000 + s440.size};
    memset(late.data, 0, 100000);
    memcpy(late.data + 100000, s440.data, s440.size);
    CHECK(!strcmp(put("Tard.mp3", late), "OK"));
    CHECK(near(listen_to(id_of("Tard"), 400).hz, 440, 0.03));
    free(late.data);
    free(noise.data);

    /* Plein : huit emplacements */
    fresh();
    for (int i = 0; i < SONS_MAX; i++) {
        char name[24];
        snprintf(name, sizeof name, "Son n° %d.mp3", i + 1);
        CHECK(!strcmp(put(name, i & 1 ? s330 : s440), "OK"));
    }
    CHECK(sons_count() == SONS_MAX && ask_list() && list.n == SONS_MAX);
    CHECK(!strcmp(put("De trop.mp3", s550), "ERR plein"));
    CHECK(ring_count() == TONE_COUNT + SONS_MAX && near(listen_to(SON_TONE_BASE + 7, 400).hz, 330, 0.03));
    /* la liste part au rythme de la file : pleine de messages d'autres modules, elle attend */
    q_room = 1;
    list_done = false;
    tell("SON ?");
    pump(4);
    CHECK(!list_done);
    pump(12);
    CHECK(list_done && list.n == SONS_MAX);
    q_room = QUEUE;
}

static void test_delete(void)
{
    fresh();
    CHECK(!strcmp(put("A.mp3", s440), "OK") && !strcmp(put("B.mp3", s330), "OK") && !strcmp(put("C.mp3", s550), "OK"));
    uint8_t b = id_of("B"), c = id_of("C");
    CHECK(b == SON_TONE_BASE + 1 && c == SON_TONE_BASE + 2);
    del_ok = del_err = -1;
    tell("SON DEL 1");
    pump(2);
    CHECK(del_ok == 1 && del_err == -1);
    CHECK(sons_take_deleted() == 1u << 1 && sons_take_deleted() == 0);
    CHECK(sons_count() == 2 && !id_of("B") && id_of("C") == c);     /* les autres gardent leur numéro */
    CHECK(ring_index_of(b) == 0 && ring_index_of(c) == TONE_COUNT + 1);
    /* le son supprimé laisse la cloche */
    heard_t h = listen_to(b, 300);
    CHECK(!voice.file && h.rms > 200);
    /* supprimer ce qui n'existe pas, ou hors des emplacements */
    del_ok = del_err = -1;
    tell("SON DEL 1");
    pump(2);
    CHECK(del_ok == 1 && sons_take_deleted() == 0);
    tell("SON DEL 99");
    pump(2);
    CHECK(del_err == 99);
    /* l'emplacement libéré est repris, et un redémarrage voit la même chose */
    CHECK(!strcmp(put("D.mp3", s660), "OK") && id_of("D") == b);
    sons_init();
    CHECK(sons_count() == 3 && id_of("D") == b && id_of("A") == SON_TONE_BASE && !id_of("B"));
    CHECK(near(listen_to(b, 400).hz, 660, 0.03));
}

static void test_transfer(void)
{
    uint8_t pkt[BL_PCM_BYTES];
    fresh();
    /* Paquets perdus, redits, en désordre : seul celui qui commence à la position attendue compte */
    tell("SON NOM Chahut");
    tell("FILE SON %lu", (unsigned long)s440.size);
    pump(2);
    CHECK(!strcmp(file_reply, "FILE GO") && sons_rx_active() && sons_rx_offset() == 0);
    memcpy(pkt, s440.data + 960, 960);
    sons_rx_data(960, pkt, 960);                    /* en avance : ignoré */
    CHECK(sons_rx_offset() == 0);
    memcpy(pkt, s440.data, 960);
    sons_rx_data(0, pkt, 960);
    sons_rx_data(0, pkt, 960);                      /* redit : ignoré */
    CHECK(sons_rx_offset() == 960);
    uint8_t pct;
    char name[SON_NAME_MAX];
    CHECK(sons_rx_progress(name, sizeof name, &pct) && !strcmp(name, "Chahut") && pct == 5);
    while (sons_rx_offset() < s440.size) {
        uint32_t off = sons_rx_offset(), n = s440.size - off < 960 ? s440.size - off : 960;
        memset(pkt, 0, sizeof pkt);
        memcpy(pkt, s440.data + off, n);
        sons_rx_data(off, pkt, (n + 3u) & ~3u);
    }
    CHECK(sons_count() == 0);                       /* rien n'existe avant la fin vérifiée */
    file_reply[0] = 0;
    tell("FILE END %08lx", (unsigned long)bl_crc32(0, s440.data, s440.size));
    pump(2);
    CHECK(!strcmp(file_reply, "FILE OK") && sons_count() == 1 && !sons_rx_active());
    CHECK(!sons_rx_progress(name, sizeof name, &pct));

    /* Le module abandonne en route */
    tell("SON NOM Abandon");
    tell("FILE SON %lu", (unsigned long)s330.size);
    pump(2);
    memcpy(pkt, s330.data, 960);
    sons_rx_data(0, pkt, 960);
    CHECK(tell("FILE ABORT") && !sons_rx_active() && sons_count() == 1);
    /* … ou ne dit plus rien : la réception s'arrête d'elle-même */
    tell("SON NOM Silence");
    tell("FILE SON %lu", (unsigned long)s330.size);
    pump(2);
    sons_rx_data(0, pkt, 960);
    now_ms += 19000;
    pump(1);
    CHECK(sons_rx_active());
    now_ms += 2000;
    pump(1);
    CHECK(!sons_rx_active() && sons_count() == 1);
    /* … ou annonce une fin alors qu'il manque des octets */
    tell("SON NOM Court");
    tell("FILE SON %lu", (unsigned long)s330.size);
    pump(2);
    sons_rx_data(0, pkt, 960);
    file_reply[0] = 0;
    tell("FILE END %08lx", (unsigned long)bl_crc32(0, s330.data, s330.size));
    pump(2);
    CHECK(!strcmp(file_reply, "FILE ERR incomplet") && sons_count() == 1);

    /* Un micrologiciel arrive pendant un son : il passe devant, et ses messages ne sont pas pris ici */
    tell("SON NOM Devant");
    tell("FILE SON %lu", (unsigned long)s330.size);
    pump(2);
    CHECK(sons_rx_active());
    CHECK(!tell("FILE BEGIN 1100000") && !sons_rx_active());
    CHECK(!tell("FILE END 12345678") && !tell("FILE ABORT"));
    /* messages qui ne sont pas pour les sons */
    CHECK(!tell("UPDATE V2") && !tell("HELLO bt_modem 0.13.0 cablage A") && !tell("SONNERIE"));
    CHECK(tell("SON bizarre"));
    /* sans nom annoncé : un nom par défaut */
    file_reply[0] = 0;
    CHECK(!strcmp(put_as("", s330, s330.size, 0), "OK"));
    CHECK(id_of("Son") != 0 && sons_count() == 2);

    /* Taille impaire, et son qui commence à une position impaire : la flash ne s'écrit et ne se lit
     * que par nombres pairs */
    blob_t odd = {malloc(s440.size + 1), s440.size - 1};
    memcpy(odd.data, s440.data, odd.size);
    CHECK(!strcmp(put("Impair.mp3", odd), "OK"));
    CHECK(near(listen_to(id_of("Impair"), 2600).hz, 440, 0.04) && voice.file);
    odd.size = s440.size + 1;
    odd.data[0] = 0;
    memcpy(odd.data + 1, s440.data, s440.size);
    CHECK(!strcmp(put("Décalé.mp3", odd), "OK"));
    heard_t h = listen_to(id_of("Décalé"), 2600);
    CHECK(voice.file && near(h.hz, 440, 0.04));
    free(odd.data);
}

static void test_big(void)
{
    fresh();
    /* La taille maximale, au dernier octet : acceptée, relue, jouée ; les blocs sont effacés au fil
     * de l'eau, un par 128 Kio */
    blob_t big = repeat(s440, SON_MAX_BYTES);
    unsigned e0 = erases;
    CHECK(!strcmp(put("Grand.mp3", big), "OK"));
    CHECK(erases - e0 == SON_MAX_BYTES / BLK + 1);          /* plus l'en-tête */
    CHECK(ask_list() && list.n == 1 && list.it[0].size == SON_MAX_BYTES);
    heard_t h = listen_to(id_of("Grand"), 1000);
    CHECK(voice.file && near(h.hz, 440, 0.03));
    /* un autre son, juste derrière, ne le touche pas */
    CHECK(!strcmp(put("Voisin.mp3", s330), "OK"));
    CHECK(near(listen_to(id_of("Voisin"), 500).hz, 330, 0.03));
    h = listen_to(id_of("Grand"), 500);
    CHECK(voice.file && near(h.hz, 440, 0.03));
    free(big.data);
    /* un fichier plus petit remis au même emplacement : l'ancien contenu ne reparaît pas */
    tell("SON DEL 0");
    pump(2);
    CHECK(!strcmp(put("Petit.mp3", s660), "OK") && id_of("Petit") == SON_TONE_BASE);
    h = listen_to(SON_TONE_BASE, 4000);
    CHECK(voice.file && near(h.hz, 660, 0.04));
}

static void test_flash_faults(void)
{
    /* Écriture refusée au milieu d'un fichier */
    fresh();
    CHECK(!strcmp(put("Bon.mp3", s440), "OK"));
    fail_write_in = 5;
    CHECK(!strcmp(put("Panne.mp3", s330), "ERR flash externe"));
    CHECK(sons_count() == 1 && !sons_rx_active());
    /* Un octet mal écrit sans que la flash le dise : la relecture le voit */
    flip_on_write = true;
    CHECK(!strcmp(put("Travers.mp3", s330), "ERR flash externe"));
    CHECK(sons_count() == 1);
    /* … et le fichier suivant passe, au même emplacement */
    CHECK(!strcmp(put("Ensuite.mp3", s330), "OK") && id_of("Ensuite") == SON_TONE_BASE + 1);
    /* En-tête qui ne s'écrit pas : le fichier n'existe pas */
    writes = 0;
    CHECK(!strcmp(put("Compte.mp3", s660), "OK"));
    unsigned per_file = writes;
    tell("SON DEL 2");
    pump(2);
    fail_write_in = (int)per_file - 1;                      /* la dernière écriture : l'en-tête */
    CHECK(!strcmp(put("Sans tête.mp3", s660), "ERR flash externe"));
    sons_init();
    CHECK(sons_count() == 2 && !id_of("Sans tête"));

    /* Contenu abîmé après coup (flash usée) : la lecture le voit, la cloche prend la place */
    uint8_t id = id_of("Ensuite");
    for (uint32_t a = 0x01000000u + SON_MAX_BYTES; a < 0x01000000u + SON_MAX_BYTES + BLK; a += 2)
        blk(a, true)[a % BLK] = 0x00;
    heard_t h = listen_to(id, 600);
    CHECK(!voice.file && h.rms > 200);
    /* l'autre son n'en souffre pas */
    h = listen_to(id_of("Bon"), 400);
    CHECK(voice.file && near(h.hz, 440, 0.03));
    /* En-tête abîmé : le fichier disparaît au redémarrage, sans emporter les autres */
    blk(0x00F00000u, true)[4] ^= 0xFF;
    sons_init();
    CHECK(sons_count() == 1 && !id_of("Bon") && id_of("Ensuite") == id);

    /* Flash qui cesse de répondre pendant qu'un son joue */
    fresh();
    CHECK(!strcmp(put("Bon.mp3", repeat(s440, 200000)), "OK"));
    ring_voice_init(&voice, SON_TONE_BASE, 48000);
    CHECK(listen_more(300).rms > 1000 && voice.file);
    flash_dead = true;
    h = listen_more(1500);
    CHECK(!voice.file && h.rms > 200);                      /* la cloche a pris la suite */
    /* … et au démarrage : pas de sons, les numéros de fichiers donnent la cloche, rien ne s'arrête */
    sons_init();
    CHECK(!sons_ready() && sons_count() == 0 && ring_count() == TONE_COUNT);
    CHECK(listen_to(SON_TONE_BASE, 300).rms > 200 && !voice.file);
    CHECK(!strcmp(put("Rien.mp3", s440), "ERR flash externe"));
    CHECK(ask_list() && list.n == 0 && list.slots == 0);
    del_err = -1;
    tell("SON DEL 0");
    pump(2);
    CHECK(del_err == 0);

    /* Adresses hautes repliées sur les basses : écrire un son détruirait la mise à jour rangée en bas.
     * Le poste le voit au démarrage et n'écrit rien. */
    fresh();
    static const uint8_t stage[16] = {'R', 'R', 'U', 'P', 0x10, 0x20, 0x11, 0x00, 1, 2, 3, 4, 5, 6, 7, 8};
    extflash_write(0x000000, stage, sizeof stage);
    extflash_write(0x200000, stage, sizeof stage);
    sons_init();
    CHECK(sons_ready());                                    /* flash saine : en-têtes de mise à jour ou non */
    wrap_mask = 0x00FFFFFFu;                                /* puces restées en adresses de 3 octets */
    unsigned e0 = erases, w0 = writes;
    sons_init();
    CHECK(!sons_ready());
    CHECK(!strcmp(put("Danger.mp3", s440), "ERR flash externe"));
    CHECK(erases == e0 && writes == w0);
    uint8_t back[16];
    extflash_read(0, back, sizeof back);
    CHECK(!memcmp(back, stage, sizeof back));
    wrap_mask = 0x01FFFFFFu;                                /* repli à 32 Mo */
    sons_init();
    CHECK(!sons_ready());
    wrap_mask = 0x03FFFFFFu;                                /* repli à 64 Mo */
    sons_init();
    CHECK(!sons_ready());
}

static void test_module_list(void)
{
    /* Une liste interrompue (radio redémarrée) ne se mélange pas à la suivante */
    sonscat_t b = {0};
    int slot;
    CHECK(sonscat_command(&b, "SON = 0 1000 Un", &slot) == SONSCAT_MORE);
    CHECK(sonscat_command(&b, "SON = 3 2000 Deux mots", &slot) == SONSCAT_MORE && b.n == 2);
    CHECK(sonscat_command(&b, "SON = 1 3000 Autre liste", &slot) == SONSCAT_MORE && b.n == 1);
    CHECK(sonscat_command(&b, "SON = 5 4000  Espace devant", &slot) == SONSCAT_MORE);
    CHECK(sonscat_command(&b, "SON FIN 2 8 8388608", &slot) == SONSCAT_LIST_DONE);
    CHECK(b.n == 2 && b.slots == 8 && b.max_bytes == 8388608 && !strcmp(b.it[0].name, "Autre liste") && b.it[1].slot == 5);
    CHECK(!strcmp(b.it[1].name, " Espace devant"));
    /* lignes restées d'une liste coupée, puis la fin d'une liste vide */
    memset(&b, 0, sizeof b);
    sonscat_command(&b, "SON = 2 1000 Reste", &slot);
    CHECK(sonscat_command(&b, "SON FIN 0 8 8388608", &slot) == SONSCAT_LIST_DONE && b.n == 0 && b.slots == 8);
    CHECK(sonscat_command(&b, "SON DEL OK 4", &slot) == SONSCAT_DEL_OK && slot == 4);
    CHECK(sonscat_command(&b, "SON DEL ERR 7", &slot) == SONSCAT_DEL_ERR && slot == 7);
    CHECK(sonscat_command(&b, "SONNERIE", &slot) == SONSCAT_NOT_MINE && sonscat_command(&b, "NET STA 1.2.3.4", &slot) == SONSCAT_NOT_MINE);
    CHECK(sonscat_command(&b, "SON = x", &slot) == SONSCAT_MORE && sonscat_command(&b, "SON = 1 12", &slot) == SONSCAT_MORE);
    /* JSON : guillemets et barres échappés, tampon trop petit signalé plutôt que coupé */
    memset(&b, 0, sizeof b);
    b.n = 1;
    b.slots = 8;
    b.max_bytes = 8388608;
    snprintf(b.it[0].name, sizeof b.it[0].name, "a\"b\\c");
    char json[256], tiny[40];
    sonscat_json(&b, true, json, sizeof json);
    CHECK(strstr(json, "\"nom\":\"a\\\"b\\\\c\"}]}"));
    sonscat_json(&b, true, tiny, sizeof tiny);
    CHECK(!strcmp(tiny, "{\"ok\":false}"));
    /* seize fichiers aux noms les plus longs tiennent dans le tampon de update.c */
    b.n = SONSCAT_MAX;
    for (int i = 0; i < SONSCAT_MAX; i++) {
        b.it[i].slot = i;
        b.it[i].size = 8388608;
        memset(b.it[i].name, '"', SONSCAT_NAME - 1);
        b.it[i].name[SONSCAT_NAME - 1] = 0;
    }
    static char full[SONSCAT_MAX * (2 * SONSCAT_NAME + 48) + 96];
    size_t n = sonscat_json(&b, true, full, sizeof full);
    CHECK(n > 1000 && full[n - 1] == '}' && full[n - 2] == ']' && strstr(full, "\"i\":15"));
}

int main(int argc, char **argv)
{
    banc_traces = argc > 1 && !strcmp(argv[1], "-v");
    s440 = load("ton_440_44k_stereo.mp3");
    s330 = load("ton_330_22k_mono.mp3");
    s550 = load("ton_550_48k_id3.mp3");
    s660 = load("ton_660_16k_mono.mp3");
    test_names();
    test_module_list();
    test_empty();
    test_store_and_play();
    test_refusals();
    test_delete();
    test_transfer();
    test_big();
    test_flash_faults();
    printf("sons : %d contrôles, %d échec(s)\n", checks, fails);
    return fails != 0;
}
