/* Banc d'essai : le vrai code du replay du module (replay.c, rpapi.c, m4a.c, chan.c) sur un ESP32
 * émulé, relié à Internet par la carte réseau de QEMU, face aux vrais serveurs de Radio France.
 * Ce fichier tient lieu du reste du module (liaison, Wi-Fi) et de la radio : il envoie les
 * commandes qu'elle envoie, et reçoit les canaux de données par son vrai code (rpchan.c).
 *
 * Déroulement : épisodes d'« Affaires sensibles » pour une radio qui ne lit que le MP3, puis pour
 * une radio qui lit l'AAC ; écoute d'un épisode en M4A depuis le début, puis depuis sa vingt-cinquième
 * minute, chaque trame reçue étant contrôlée ; une journée de France Inter des deux façons ; écoute
 * d'une émission en MP3, pour l'ancien chemin. */
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "btlink_proto.h"
#include "chan.h"
#include "esp_eth.h"
#include "esp_eth_mac_openeth.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "link.h"
#include "memoire.h"
#include "net.h"
#include "nvs_flash.h"
#include "replay.h"
#include "rpchan.h"

static int fails;
#define CHECK(c) do { bool ok_ = (c); printf("%s %s\n", ok_ ? "BON   " : "ÉCHEC ", #c); fails += !ok_; } while (0)

/* ---------------------------------------------------------------- ce que le module dit à la radio */

static struct {
    unsigned gen;
    unsigned long bytes, rate;
    char kind[4], err[16];
    volatile int seen;          /* 1 : annonce de l'écoute, 2 : erreur */
} info;
static volatile bool key_ok;

void link_event(const char *fmt, ...)
{
    char m[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(m, sizeof m, fmt, ap);
    va_end(ap);
    printf("   radio ← %s%s\n", m, n >= BL_MSG_MAX ? "   (TROP LONG)" : "");
    fails += n >= BL_MSG_MAX;
    info.kind[0] = 0;
    if (sscanf(m, "RP INFO %u %lu %lu %3s", &info.gen, &info.bytes, &info.rate, info.kind) >= 3)
        info.seen = 1;
    else if (sscanf(m, "RP ERR %u %15s", &info.gen, info.err) == 2)
        info.seen = 2;
    else if (!strcmp(m, "RP KEY OK"))
        key_ok = true;
}

/* la file des messages vers la radio n'est jamais pleine ici (titres des radios en ligne, replay.c) */
bool link_event_room(unsigned n) { return true; }

/* ---------------------------------------------------------------- le reste du module */

static char ip[16];
static SemaphoreHandle_t have_ip;
void net_setup(void) {}
net_result_t net_up(uint32_t ms) { return ip[0] ? NET_OK : NET_UNREACHABLE; }
void net_down(void) {}
/* pas de page de configuration ici : aucun fichier n'arrive par elle (update.c) */
bool update_installing(void) { return false; }

static void on_ip(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    const ip_event_got_ip_t *e = data;
    snprintf(ip, sizeof ip, IPSTR, IP2STR(&e->ip_info.ip));
    xSemaphoreGive(have_ip);
}

static void network(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_config_t nc = ESP_NETIF_DEFAULT_ETH();
    esp_netif_t *nif = esp_netif_new(&nc);
    eth_mac_config_t mac_cfg = ETH_MAC_DEFAULT_CONFIG();
    eth_phy_config_t phy_cfg = ETH_PHY_DEFAULT_CONFIG();
    phy_cfg.autonego_timeout_ms = 100;
    phy_cfg.reset_gpio_num = -1;
    esp_eth_config_t cfg = ETH_DEFAULT_CONFIG(esp_eth_mac_new_openeth(&mac_cfg), esp_eth_phy_new_generic(&phy_cfg));
    esp_eth_handle_t eth;
    ESP_ERROR_CHECK(esp_eth_driver_install(&cfg, &eth));
    ESP_ERROR_CHECK(esp_netif_attach(nif, esp_eth_new_netif_glue(eth)));
    esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, on_ip, NULL);
    ESP_ERROR_CHECK(esp_eth_start(eth));
    if (!xSemaphoreTake(have_ip, pdMS_TO_TICKS(20000)))
        printf("ÉCHEC  pas d'adresse IP\n");
}

/* ---------------------------------------------------------------- la radio : canaux de données */

/* Liste reçue, en texte */
static struct {
    char text[24000];
    uint32_t len;
    volatile bool done;
} li;

/* Son reçu : chaque trame ADTS est contrôlée au passage (en-tête, enchaînement) */
static struct {
    volatile uint32_t bytes;
    volatile bool done, want;
    bool aac;
    uint8_t head[8];
    uint32_t head_n, skip, frames, bad, biggest;
    uint8_t first[4];
} au;

static void audio_reset(bool aac)
{
    memset(&au, 0, sizeof au);
    au.aac = aac;
    au.want = true;
}

static void audio_bytes(const uint8_t *p, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        if (au.bytes + i < 4)
            au.first[au.bytes + i] = p[i];
        if (!au.aac)
            continue;
        if (au.skip) {
            au.skip--;
            continue;
        }
        au.head[au.head_n++] = p[i];
        if (au.head_n < 7)
            continue;
        au.head_n = 0;
        const uint8_t *h = au.head;
        uint32_t len = (uint32_t)(h[3] & 3) << 11 | (uint32_t)h[4] << 3 | h[5] >> 5;
        /* MPEG-4, sans CRC, profil LC, 48 ou 44,1 kHz, une ou deux voies, un seul bloc par trame */
        bool ok = h[0] == 0xFF && h[1] == 0xF1 && h[2] >> 6 == 1 && ((h[2] >> 2 & 15) == 3 || (h[2] >> 2 & 15) == 4) &&
                  len > 7 && len <= 8191 && (h[6] & 3) == 0;
        if (!ok) {
            if (au.bad++ < 3)
                printf("   trame %" PRIu32 " : en-tête %02x %02x %02x %02x %02x %02x %02x\n", au.frames, h[0], h[1], h[2], h[3], h[4],
                       h[5], h[6]);
            continue;
        }
        au.frames++;
        au.skip = len - 7;
        if (len > au.biggest)
            au.biggest = len;
    }
    au.bytes += n;
}

static bool op_want(int ch) { return ch == BL_CH_LIST ? !li.done : au.want && !au.done; }
static uint32_t op_room(int ch) { return 65536; }
static void op_data(int ch, const uint8_t *p, uint32_t n)
{
    if (ch == BL_CH_AUDIO) {
        audio_bytes(p, n);
    } else if (li.len + n < sizeof li.text) {
        memcpy(li.text + li.len, p, n);
        li.len += n;
        li.text[li.len] = 0;
    }
}
static void op_end(int ch)
{
    if (ch == BL_CH_LIST)
        li.done = true;
    else
        au.done = true;
}
static const rpchan_ops_t ops = {op_want, op_room, op_data, op_end};

/* La liaison : un paquet par milliseconde au plus, comme la vraie (bien plus que le débit du son) */
static void link_task(void *arg)
{
    static uint8_t pkt[BL_PCM_BYTES];
    for (;;) {
        uint32_t g;
        if (rpchan_grant(&g)) {
            chan_grant(g);
            if (chan_fill(pkt))
                rpchan_receive(pkt);
        }
        vTaskDelay(1);
    }
}

/* ---------------------------------------------------------------- gestes de la radio */

static void say(const char *cmd)
{
    if (strncmp(cmd, "RP KEY ", 7))
        printf("-- %s\n", cmd);
    CHECK(replay_command(cmd));
}

static struct {
    int items, hidden;
    uint32_t first_id, ids[40], starts[40];
    char first_title[96], cursor[24], error[16];
} got;

/* Demande une liste et l'attend. `cmd` porte « %u » à la place du numéro de flux. */
static void list(const char *cmd, int seconds)
{
    char c[BL_MSG_MAX + 16];
    li.len = 0;
    li.done = false;
    li.text[0] = 0;
    snprintf(c, sizeof c, cmd, (unsigned)rpchan_open(BL_CH_LIST));
    TickType_t t0 = xTaskGetTickCount();
    say(c);
    while (!li.done && xTaskGetTickCount() - t0 < pdMS_TO_TICKS(seconds * 1000))
        vTaskDelay(20);
    memset(&got, 0, sizeof got);
    got.hidden = -1;
    for (char *s = li.text, *e; (e = strchr(s, '\n')) != NULL; s = e + 1) {
        *e = 0;
        if (s[0] == 'I') {
            uint32_t id = strtoul(s + 2, NULL, 10);
            const char *title = strrchr(s, '\t');
            if (got.items < 40) {
                const char *t = strchr(s + 2, '\t');
                got.ids[got.items] = id;
                got.starts[got.items] = t ? strtoul(t + 1, NULL, 10) : 0;
            }
            if (!got.items++) {
                got.first_id = id;
                snprintf(got.first_title, sizeof got.first_title, "%s", title ? title + 1 : "");
            }
        } else if (s[0] == 'N') {
            sscanf(s, "N\t%d\t%23s", &got.hidden, got.cursor);
        } else if (s[0] == 'E') {
            snprintf(got.error, sizeof got.error, "%s", s + 2);
        }
    }
    printf("   %s en %lu ms : %d écoutables, %d sans fichier%s%s ; première : « %s »\n", li.done ? "liste" : "PAS DE RÉPONSE",
           (unsigned long)pdTICKS_TO_MS(xTaskGetTickCount() - t0), got.items, got.hidden, got.error[0] ? ", erreur " : "", got.error,
           got.first_title);
}

/* Demande une page des épisodes de l'émission `url` : son adresse par morceaux, comme le fait la
 * radio pour une favorite, puis la demande ; `cursor` vaut « - » pour la première page. */
static void show_list(const char *url, const char *cursor, int seconds)
{
    char c[BL_MSG_MAX + 16];
    for (size_t at = 0; at < strlen(url); at += 40) {
        snprintf(c, sizeof c, "RP U%c %.40s", at ? '+' : '=', url + at);
        say(c);
    }
    snprintf(c, sizeof c, "RP SHOWU %u %s %%u", (unsigned)strlen(url), cursor);
    list(c, seconds);
}

/* Écoute l'émission `id` depuis la seconde `sec`, jusqu'à `bytes` octets reçus. Retourne le temps
 * mis à recevoir le premier octet, en ms ; -1 si rien n'est venu. */
static int play(uint32_t id, uint32_t sec, bool aac, uint32_t bytes, int seconds)
{
    char c[BL_MSG_MAX];
    audio_reset(aac);
    info.seen = 0;
    info.err[0] = 0;
    snprintf(c, sizeof c, "RP PLAY %" PRIu32 " %" PRIu32 " %u", id, sec, (unsigned)rpchan_open(BL_CH_AUDIO));
    TickType_t t0 = xTaskGetTickCount(), first = 0;
    say(c);
    while (au.bytes < bytes && !au.done && info.seen != 2 && xTaskGetTickCount() - t0 < pdMS_TO_TICKS(seconds * 1000)) {
        if (au.bytes && !first)
            first = xTaskGetTickCount() - t0;
        vTaskDelay(10);
    }
    uint32_t ms = pdTICKS_TO_MS(xTaskGetTickCount() - t0);
    au.want = false;
    printf("   %" PRIu32 " octets en %" PRIu32 " ms (premier après %lu ms) ; %" PRIu32 " trames, %" PRIu32 " fausses, la plus longue %" PRIu32
           " octets ; début %02x %02x %02x %02x\n",
           au.bytes, ms, (unsigned long)pdTICKS_TO_MS(first), au.frames, au.bad, au.biggest, au.first[0], au.first[1], au.first[2],
           au.first[3]);
    return au.bytes ? (int)pdTICKS_TO_MS(first) : -1;
}

/* ---------------------------------------------------------------- mémoire serrée */

#ifdef BANC_SERRE
/* Allocations refusées : les premières sont gardées, pour dire à la fin ce qui a manqué */
static struct {
    size_t size;
    uint32_t caps;
    const char *fn;
} refus[24];
static volatile uint32_t refus_n;
static uint32_t refus_avant;

static void on_refus(size_t size, uint32_t caps, const char *fn)
{
    uint32_t i = refus_n++;
    if (i < sizeof refus / sizeof refus[0]) {
        refus[i].size = size;
        refus[i].caps = caps;
        refus[i].fn = fn;
    }
}

/* Met la mémoire interne dans l'état du poste quand Bluetooth, Wi-Fi et page de configuration
 * tournent ensemble : `keep` octets libres, en morceaux de `hole` octets au plus. Tout est pris par
 * blocs de `hole`, puis un bloc sur deux est rendu : ses voisins restent pris, il ne se recolle à
 * rien. */
static void squeeze(size_t keep, size_t hole)
{
    typedef struct blk {
        struct blk *next;
    } blk_t;
    blk_t *all = NULL, *b;
    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    while ((b = heap_caps_malloc(hole, caps)) != NULL) {
        b->next = all;
        all = b;
    }
    for (size_t n = hole / 2; n >= 16; n /= 2)      /* les restes, jusqu'aux miettes */
        while (heap_caps_malloc(n, caps))
            ;
    for (b = all; b && heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) < keep;) {
        blk_t *kept = b->next, *next = kept ? kept->next : NULL;
        heap_caps_free(b);
        b = next;
    }
    refus_avant = refus_n;
    printf("   mémoire serrée : interne %u octets libres, plus grand bloc %u\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
}

static void refus_report(void)
{
    uint32_t n = refus_n;
    printf("   allocations refusées depuis que la mémoire est serrée : %lu\n", (unsigned long)(n - refus_avant));
    for (uint32_t i = refus_avant; i < n && i < sizeof refus / sizeof refus[0]; i++)
        printf("     %u octets, mémoire %s, %s\n", (unsigned)refus[i].size,
               refus[i].caps & MALLOC_CAP_SPIRAM ? "externe" : refus[i].caps & (MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA) ? "interne" : "au choix",
               refus[i].fn ? refus[i].fn : "?");
}
#endif

static void memory(const char *when)
{
    TaskHandle_t p = xTaskGetHandle("rp_play"), l = xTaskGetHandle("rp_list");
    memoire_poll();
    printf("   mémoire %s : interne %u libres (au plus bas %u), externe %u libres (au plus bas %u) ; piles : écoute %u, listes %u\n",
           when, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM),
           p ? (unsigned)uxTaskGetStackHighWaterMark(p) : 0, l ? (unsigned)uxTaskGetStackHighWaterMark(l) : 0);
}

void app_main(void)
{
    static const char show[] = "https://www.radiofrance.fr/franceinter/podcasts/affaires-sensibles";
    char c[BL_MSG_MAX + 16];
    have_ip = xSemaphoreCreateBinary();
    nvs_flash_init();
    memoire_init();
#ifdef BANC_SANS_REPLI
    heap_caps_malloc_extmem_enable((size_t)-1);     /* malloc() du module 0.14.0 : mémoire interne seule */
    printf("ESSAI SANS REPLI : malloc() ne sert que la mémoire interne, comme le module 0.14.0\n");
#endif
    esp_log_level_set("HTTP_CLIENT", ESP_LOG_ERROR);
    printf("\n== banc du replay ==\n");
    CHECK(heap_caps_get_total_size(MALLOC_CAP_SPIRAM) >= 2 * 1024 * 1024);
    network();
    printf("adresse %s\n", ip);
    replay_init();
    rpchan_init(&ops);
    xTaskCreatePinnedToCore(link_task, "liaison", 4096, NULL, 6, NULL, 0);

    say("RP KEY " RF_KEY);
    CHECK(key_ok);
#ifdef BANC_SERRE
    /* Le poste du 26/12/2026 : replay déjà lancé (ses tâches existent), puis plus de mémoire
     * interne. Tout ce qui suit doit marcher quand même. */
    say("RP FQ essai");
    vTaskDelay(pdMS_TO_TICKS(200));
    heap_caps_register_failed_alloc_callback(on_refus);
    squeeze(BANC_SERRE, BANC_BLOC);
#ifndef BANC_SANS_REPLI
    memoire_poll();             /* dans le module : toutes les 5 s (link.c) */
#endif
#endif

    /* --- épisodes d'une émission que Radio France ne publie presque plus qu'en M4A --- */
    printf("\n-- épisodes d'Affaires sensibles, pour une radio qui ne lit que le MP3 : l'Open API seule\n");
    show_list(show, "-", 60);
    int mp3_only = got.items;
    CHECK(li.done && !got.error[0] && got.items + got.hidden == 20 && got.cursor[0] && got.cursor[0] != '#');

    /* --- la liste du site, complétée par l'API : tout s'écoute, rediffusions comprises --- */
    printf("\n-- les mêmes, pour une radio qui lit l'AAC : la liste du site, complétée par l'API\n");
    say("RP CAP 1");
    show_list(show, "-", 90);
    CHECK(li.done && !got.error[0] && got.items >= 19 && got.items > mp3_only + 10 && got.items + got.hidden == 20);
    CHECK(!strcmp(got.cursor, "#2"));
    uint32_t episode = got.first_id, page1[40];
    int n1 = got.items < 40 ? got.items : 40;
    memcpy(page1, got.starts, sizeof page1);

    printf("\n-- page suivante : le site seul\n");
    show_list(show, "#2", 60);
    CHECK(li.done && !got.error[0] && got.items >= 15 && got.items + got.hidden == 20 && !strcmp(got.cursor, "#3"));
    /* aucune diffusion de la première page ne revient dans la deuxième : on compare les heures de
     * diffusion, les numéros donnés par le module étant neufs à chaque ligne */
    int again = 0, timed = 0;
    for (int i = 0; i < got.items && i < 40; i++) {
        timed += got.starts[i] > 1000000000;
        for (int k = 0; k < n1; k++)
            again += got.starts[i] == page1[k];
    }
    CHECK(again == 0 && timed == (got.items < 40 ? got.items : 40));
    uint32_t older = got.ids[got.items > 0 ? (got.items < 40 ? got.items : 40) - 1 : 0];

    /* la page 181 est la dernière le 24/12/2026 ; l'émission grandit, on ne demande donc pas ici
     * qu'elle le reste (une dernière page sans suite est essayée par tests/replay) */
    printf("\n-- page 181 : les débuts de l'émission\n");
    show_list(show, "#181", 60);
    CHECK(li.done && !got.error[0] && got.items > 0 && got.items <= 20);
    uint32_t oldest = got.first_id;

    printf("\n-- au-delà de la dernière page : une erreur, pas de liste\n");
    show_list(show, "#999", 60);
    CHECK(li.done && got.error[0] && got.items == 0);

    printf("\n-- un journal que l'API donne en entier en MP3 : rien ne change, la suite vient d'elle\n");
    show_list("https://www.franceinter.fr/franceinter/podcasts/le-journal-de-7h", "-", 60);
    CHECK(li.done && !got.error[0] && got.items == 20 && got.hidden == 0 && got.cursor[0] && got.cursor[0] != '#');
    uint32_t journal = got.first_id;

    printf("\n-- une émission que ni le site ni l'API ne connaissent\n");
    show_list("https://www.radiofrance.fr/franceinter/podcasts/cette-emission-n-existe-pas", "-", 60);
    CHECK(li.done && got.items == 0);
    memory("après les listes");

    printf("\n-- écoute du journal : un MP3, l'ancien chemin\n");
    int first = play(journal, 0, false, 100000, 90);
    CHECK(info.seen == 1 && info.kind[0] != 'A' && first >= 0 && au.bytes >= 100000);

    printf("\n-- écoute d'un épisode de la page 2, puis du plus ancien de l'émission\n");
    first = play(older, 30, true, 100000, 90);
    CHECK(info.seen == 1 && first >= 0 && au.bytes >= 100000 && au.bad == 0);
    first = play(oldest, 10, false, 60000, 90);
    printf("   le plus ancien : %s\n", info.kind[0] == 'A' ? "AAC" : "MP3");
    CHECK(info.seen == 1 && first >= 0 && au.bytes >= 60000);

    /* --- écoute d'un épisode en M4A --- */
    printf("\n-- écoute du premier de la liste, depuis le début\n");
    first = play(episode, 0, true, 1500000, 180);
    CHECK(info.seen == 1 && info.kind[0] == 'A' && info.rate > 8000 && info.rate < 60000);
    uint32_t dur = info.rate ? (uint32_t)(info.bytes / info.rate) : 0;
    printf("   durée annoncée : %" PRIu32 " min %02" PRIu32 " s\n", dur / 60, dur % 60);
    CHECK(dur > 120 && dur < 4 * 3600);
    CHECK(first >= 0 && au.bytes >= 1500000 && au.frames > 1500 && au.bad == 0);
    CHECK(au.first[0] == 0xFF && au.first[1] == 0xF1);
    memory("pendant l'écoute");

    printf("\n-- saut à la moitié de l'épisode : il est déjà connu, seul le son est redemandé\n");
    first = play(episode, dur / 2, true, 400000, 60);
    CHECK(info.seen == 1 && first >= 0 && first < 15000 && au.bytes >= 400000 && au.frames > 400 && au.bad == 0);
    CHECK(au.first[0] == 0xFF && au.first[1] == 0xF1);

    printf("\n-- dix dernières secondes : le flux se termine de lui-même\n");
    first = play(episode, dur > 10 ? dur - 10 : 0, true, 100000000, 60);
    CHECK(info.seen == 1 && first >= 0 && au.done && au.bad == 0 && au.frames > 300 && au.frames < 700 && au.skip == 0 && au.head_n == 0);

    printf("\n-- au-delà de la fin : rien à envoyer, le flux se termine\n");
    play(episode, dur + 100, true, 100000000, 30);
    CHECK(info.seen == 1 && au.done && au.bytes == 0);
    say("RP STOP");

    /* --- une journée de France Inter, des deux façons --- */
    uint32_t day = (uint32_t)(BANC_NOW / 86400 - 1) * 86400 + 6 * 3600;    /* hier, 7 h à Paris en hiver */
    printf("\n-- France Inter hier de 7 h à 10 h, pour une radio qui ne lit que le MP3\n");
    say("RP CAP 0");
    snprintf(c, sizeof c, "RP DAY FRANCEINTER %" PRIu32 " 3 %%u", day);
    list(c, 90);
    CHECK(li.done && !got.error[0] && got.items > 0);
    int day_mp3 = got.items, day_hidden = got.hidden;
    uint32_t mp3_id = got.first_id;

    printf("\n-- écoute d'une émission en MP3 : l'ancien chemin\n");
    first = play(mp3_id, 0, false, 300000, 90);
    CHECK(info.seen == 1 && info.kind[0] != 'A' && first >= 0 && au.bytes >= 300000);
    CHECK(au.first[0] == 0xFF && (au.first[1] & 0xE6) == 0xE2);       /* trame MP3 */
    first = play(mp3_id, 60, false, 100000, 60);
    CHECK(info.seen == 1 && first >= 0 && au.bytes >= 100000);
    say("RP STOP");

    printf("\n-- la même tranche, pour une radio qui lit l'AAC\n");
    say("RP CAP 1");
    snprintf(c, sizeof c, "RP DAY FRANCEINTER %" PRIu32 " 3 %%u", day);
    list(c, 90);
    CHECK(li.done && !got.error[0] && got.items > day_mp3 && got.items + got.hidden == day_mp3 + day_hidden);

    /* toutes les diffusions de la tranche s'ouvrent : MP3 donné par l'API, ou fichier trouvé dans la page */
    printf("\n-- chacune de ces diffusions s'ouvre-t-elle ?\n");
    int opened = 0, tried = 0, aac_n = 0;
    uint32_t ids[40];
    int n_ids = got.items < 40 ? got.items : 40;
    memcpy(ids, got.ids, sizeof ids);
    for (int i = 0; i < n_ids; i++) {
        info.seen = 0;
        play(ids[i], 30, false, 20000, 90);
        tried++;
        opened += info.seen == 1 && au.bytes >= 20000;
        aac_n += info.seen == 1 && info.kind[0] == 'A';
    }
    printf("   %d ouvertes sur %d, dont %d en AAC\n", opened, tried, aac_n);
    CHECK(opened == tried && aac_n > 0 && aac_n < tried);
    say("RP STOP");
    say("RP STAT");
    memory("à la fin");
#ifdef BANC_SERRE
    refus_report();
#endif
    printf("\n== %d échec(s) ==\n", fails);
    vTaskDelay(portMAX_DELAY);
}
