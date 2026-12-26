/* Banc d'essai des radios en ligne : le vrai code du module (replay.c, wradio.c, chan.c) sur un ESP32
 * émulé, relié à Internet par la carte réseau de QEMU, face aux vrais serveurs : l'annuaire
 * radio-browser.info et les flux de quelques stations. Ce fichier tient lieu du reste du module
 * (liaison, Wi-Fi) et de la radio : il envoie les commandes qu'elle envoie, et reçoit les canaux de
 * données par son vrai code (rpchan.c).
 *
 * Déroulement : les plus écoutées de France, une recherche par nom, une recherche sans résultat ;
 * l'écoute de stations en MP3 et en AAC, par HTTPS et par HTTP, avec et sans titres glissés dans le
 * flux, derrière une redirection ; ce qui ne se lit pas (HLS, adresse morte, adresse mal arrivée) ;
 * une longue pause, après laquelle le flux doit reprendre ; la mémoire à la fin.
 * Chaque trame reçue est contrôlée : un titre mal retiré du flux se verrait aussitôt. */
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
/* Titre en cours, reçu par morceaux comme le fait la radio (rpplayer.c) */
static char title[128], title_in[128];
static volatile int titles, title_bad;

void link_event(const char *fmt, ...)
{
    char m[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(m, sizeof m, fmt, ap);
    va_end(ap);
    printf("   radio ← %s%s\n", m, n >= BL_MSG_MAX ? "   (TROP LONG)" : "");
    fails += n >= BL_MSG_MAX;
    if (!strncmp(m, "RP T", 4) && (m[4] == '=' || m[4] == '+' || m[4] == '.') && m[5] == ' ') {
        char *end;
        strtoul(m + 6, &end, 10);
        if (m[4] == '.') {
            if (strlen(title_in) == strtoul(end, NULL, 10)) {
                snprintf(title, sizeof title, "%s", title_in);
                titles++;
            } else {
                title_bad++;
            }
            return;
        }
        if (m[4] == '=')
            title_in[0] = 0;
        if (*end == ' ')
            end++;
        snprintf(title_in + strlen(title_in), sizeof title_in - strlen(title_in), "%s", end);
        return;
    }
    info.kind[0] = 0;
    if (sscanf(m, "RP INFO %u %lu %lu %3s", &info.gen, &info.bytes, &info.rate, info.kind) >= 3)
        info.seen = 1;
    else if (sscanf(m, "RP ERR %u %15s", &info.gen, info.err) == 2)
        info.seen = 2;
}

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

/* Son reçu : les trames sont suivies une à une, MP3 ou ADTS. Tant qu'elles s'enchaînent, le flux
 * est sain ; un octet de trop ou de moins (un titre mal retiré) et l'enchaînement casse. */
static struct {
    volatile uint32_t bytes;
    volatile bool want;
    bool aac, synced;
    uint32_t n, frames, breaks, hz;
    uint8_t win[6000];
} au;

static uint32_t frame_len(const uint8_t *h, bool aac, uint32_t *hz)
{
    if (aac) {
        static const uint32_t rates[16] = {96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350};
        uint32_t len = (uint32_t)(h[3] & 3u) << 11 | (uint32_t)h[4] << 3 | h[5] >> 5;
        if (h[0] != 0xFF || (h[1] & 0xF6) != 0xF0 || !rates[h[2] >> 2 & 15] || len <= 7)
            return 0;
        *hz = rates[h[2] >> 2 & 15];
        return len;
    }
    static const uint16_t v1[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
    static const uint16_t v2[16] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};
    static const uint16_t base[3] = {44100, 48000, 32000};
    int version = h[1] >> 3 & 3, bi = h[2] >> 4, si = h[2] >> 2 & 3;
    if (h[0] != 0xFF || (h[1] & 0xE6) != 0xE2 || version == 1 || bi == 0 || bi == 15 || si == 3)
        return 0;
    uint32_t sr = base[si] >> (version == 3 ? 0 : version == 2 ? 1 : 2);
    *hz = sr;
    return (version == 3 ? 144000u : 72000u) * (version == 3 ? v1 : v2)[bi] / sr + (h[2] >> 1 & 1u);
}

static void audio_reset(bool aac)
{
    memset(&au, 0, sizeof au);
    au.aac = aac;
    au.want = true;
}

static void audio_bytes(const uint8_t *p, uint32_t n)
{
    au.bytes += n;
    while (n) {
        uint32_t k = sizeof au.win - au.n < n ? sizeof au.win - au.n : n;
        memcpy(au.win + au.n, p, k);
        au.n += k;
        p += k;
        n -= k;
        uint32_t at = 0;
        /* 3 Ko devant soi : de quoi voir une trame entière et l'en-tête de la suivante */
        while (au.n - at >= 3000) {
            uint32_t hz = 0, hz2 = 0, len = frame_len(au.win + at, au.aac, &hz);
            bool next = len && len + 7 <= au.n - at && frame_len(au.win + at + len, au.aac, &hz2) && hz2 == hz;
            if (next) {
                if (!au.synced && au.frames)
                    au.breaks++;            /* l'enchaînement s'était rompu en cours de flux */
                au.synced = true;
                au.frames++;
                au.hz = hz;
                at += len;
            } else {
                au.synced = false;          /* on cherche la trame suivante, octet par octet */
                at++;
            }
        }
        memmove(au.win, au.win + at, au.n - at);
        au.n -= at;
    }
}

static bool op_want(int ch) { return ch == BL_CH_LIST ? !li.done : au.want; }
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
    printf("-- %s\n", cmd);
    CHECK(replay_command(cmd));
}

static struct {
    int stations, mp3, aac, hidden, odd;
    bool more, fip;
    char first[80], first_url[200], error[16];
} got;

/* Demande une liste à l'annuaire et l'attend. `cmd` porte « %u » à la place du numéro de flux. */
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
        if (s[0] == 'W') {
            /* « W codec débit pays nom adresse » */
            char *f[6];
            int n = 0;
            for (char *p = s; p && n < 6; n++) {
                f[n] = p;
                p = strchr(p, '\t');
                if (p)
                    *p++ = 0;
            }
            bool ok = n == 6 && (f[1][0] == 'M' || f[1][0] == 'A') && !f[1][1] && f[4][0] &&
                      (!strncmp(f[5], "http://", 7) || !strncmp(f[5], "https://", 8)) && strlen(f[5]) < 200 && strlen(f[4]) < 64 &&
                      (strlen(f[3]) == 2 || !f[3][0]);
            got.odd += !ok;
            if (!ok)
                continue;
            got.mp3 += f[1][0] == 'M';
            got.aac += f[1][0] == 'A';
            got.fip = got.fip || !strncasecmp(f[4], "FIP", 3);
            if (!got.stations++) {
                snprintf(got.first, sizeof got.first, "%s", f[4]);
                snprintf(got.first_url, sizeof got.first_url, "%s", f[5]);
            }
        } else if (s[0] == 'N') {
            char more[4] = "";
            sscanf(s, "N\t%d\t%3s", &got.hidden, more);
            got.more = more[0] == '+';
        } else if (s[0] == 'E') {
            snprintf(got.error, sizeof got.error, "%s", s + 2);
        }
    }
    printf("   %s en %lu ms : %d stations (%d MP3, %d AAC), %d écartées%s%s%s ; première : « %s »\n",
           li.done ? "liste" : "PAS DE RÉPONSE", (unsigned long)pdTICKS_TO_MS(xTaskGetTickCount() - t0), got.stations, got.mp3, got.aac,
           got.hidden, got.more ? ", davantage" : "", got.error[0] ? ", erreur " : "", got.error, got.first);
}

/* Donne l'adresse d'un flux par morceaux, comme la radio ; `drop` : le dernier morceau se perd */
static unsigned ask(const char *url, bool drop)
{
    char c[BL_MSG_MAX + 16];
    size_t len = strlen(url);
    for (size_t at = 0; at < len; at += 40) {
        if (drop && at + 40 >= len && at)
            break;
        snprintf(c, sizeof c, "RP W%c %.40s", at ? '+' : '=', url + at);
        say(c);
    }
    unsigned gen = rpchan_open(BL_CH_AUDIO);
    snprintf(c, sizeof c, "RP WPLAY %u %u", (unsigned)len, gen);
    say(c);
    return gen;
}

/* Écoute le flux `url` pendant `seconds` secondes après son premier octet. Retourne le temps mis à
 * le recevoir, en ms ; -1 si rien n'est venu. */
static int listen(const char *url, bool aac, int seconds)
{
    audio_reset(aac);
    info.seen = 0;
    info.err[0] = 0;
    title[0] = title_in[0] = 0;
    titles = title_bad = 0;
    TickType_t t0 = xTaskGetTickCount(), first = 0;
    ask(url, false);
    while (info.seen != 2 && xTaskGetTickCount() - t0 < pdMS_TO_TICKS(45000) &&
           (!first || xTaskGetTickCount() - t0 - first < pdMS_TO_TICKS(seconds * 1000))) {
        if (au.bytes && !first)
            first = xTaskGetTickCount() - t0;
        vTaskDelay(10);
    }
    uint32_t ms = first ? pdTICKS_TO_MS(xTaskGetTickCount() - t0 - first) : 0;
    printf("   %" PRIu32 " octets en %" PRIu32 " ms (premier après %lu ms) : %" PRIu32 " octets/s ; %" PRIu32 " trames à %" PRIu32
           " Hz, %" PRIu32 " rupture(s) ; %d titre(s)%s%s\n",
           au.bytes, ms, (unsigned long)pdTICKS_TO_MS(first), ms ? (uint32_t)((uint64_t)au.bytes * 1000 / ms) : 0, au.frames, au.hz,
           au.breaks, titles, title[0] ? " : " : "", title);
    return first ? (int)pdTICKS_TO_MS(first) : -1;
}

/* Une station qui doit s'entendre : le genre annoncé, le débit, des trames qui s'enchaînent */
static void station(const char *name, const char *url, bool aac, int seconds)
{
    printf("\n-- %s\n", name);
    int first = listen(url, aac, seconds);
    CHECK(info.seen == 1 && first >= 0 && first < 20000);
    CHECK((info.kind[0] == 'A') == aac && info.bytes == 0);
    CHECK(au.frames > (uint32_t)seconds * 20 && au.breaks == 0 && title_bad == 0);
    /* au rythme du son, à peu près : la bouffée de départ en donne quelques secondes de plus */
    CHECK(!info.rate || (au.bytes > info.rate * (uint32_t)seconds * 8 / 10 && au.bytes < info.rate * (uint32_t)(seconds + 40)));
}

static void memory(const char *when)
{
    TaskHandle_t p = xTaskGetHandle("rp_play"), l = xTaskGetHandle("rp_list");
    printf("   mémoire %s : interne %u libres (au plus bas %u), externe %u libres (au plus bas %u) ; piles : écoute %u, listes %u\n",
           when, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM),
           p ? (unsigned)uxTaskGetStackHighWaterMark(p) : 0, l ? (unsigned)uxTaskGetStackHighWaterMark(l) : 0);
}

void app_main(void)
{
    have_ip = xSemaphoreCreateBinary();
    esp_log_level_set("*", ESP_LOG_WARN);
    esp_log_level_set("replay", ESP_LOG_INFO);
    nvs_flash_init();
    memoire_init();
    network();
    printf("\n== banc des radios en ligne : adresse %s ==\n", ip);
    rpchan_init(&ops);
    replay_init();
    xTaskCreate(link_task, "liaison", 4096, NULL, 6, NULL);

    /* --- l'annuaire --- */
    printf("\n-- les plus écoutées de France\n");
    list("RP WTOP FR %u", 60);
    CHECK(li.done && !got.error[0] && got.stations >= 30 && got.stations <= 60 && got.odd == 0 && got.hidden >= 0);
    CHECK(got.mp3 > 0 && got.aac > 0 && got.more);
    memory("après la première liste");
    size_t heap0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL), ext0 = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);

    printf("\n-- une recherche par nom\n");
    say("RP FQ fip");
    list("RP WFIND %u", 60);
    CHECK(li.done && !got.error[0] && got.stations >= 8 && got.odd == 0 && got.fip);
    char found_url[200];
    snprintf(found_url, sizeof found_url, "%s", got.first_url);

    printf("\n-- des mots avec espace et accent\n");
    say("RP FQ chérie fm");
    list("RP WFIND %u", 60);
    CHECK(li.done && !got.error[0] && got.stations >= 1 && got.odd == 0);

    printf("\n-- un nom que rien ne porte\n");
    say("RP FQ zzzzqqqq");
    list("RP WFIND %u", 60);
    CHECK(li.done && !got.error[0] && got.stations == 0 && got.hidden == 0 && !got.more);

    printf("\n-- un pays qui n'en est pas un\n");
    list("RP WTOP F1 %u", 30);
    CHECK(li.done && !strcmp(got.error, "DIR"));

    /* --- l'écoute --- */
    station("France Inter, MP3 par HTTPS", "https://icecast.radiofrance.fr/franceinter-midfi.mp3", false, 15);
    CHECK(info.rate == 16000);
    station("Mon petit France Inter", "https://icecast.radiofrance.fr/monpetitfranceinter-midfi.mp3", false, 8);
    station("FIP, AAC à 192 kbit/s", "https://icecast.radiofrance.fr/fip-hifi.aac", true, 15);
    CHECK(info.rate == 24000);
    station("franceinfo en « lofi » : HE-AAC à 32 kbit/s", "https://icecast.radiofrance.fr/franceinfo-lofi.aac", true, 10);
    CHECK(au.hz == 24000);                  /* le cœur du flux : la radio en tire du 48 kHz */
    station("RFI, MP3 à 22,05 kHz, serveur en HTTP/1.0", "https://rfiafrique64k.ice.infomaniak.ch/rfimonde-64.mp3", false, 8);
    CHECK(au.hz == 22050);
    station("Skyrock, par HTTP sans chiffrement", "http://icecast.skyrock.net/s/natio_mp3_128k", false, 8);
    station("France Inter par son ancienne adresse, qui renvoie ailleurs", "http://direct.franceinter.fr/live/franceinter-midfi.mp3", false, 8);
    /* un flux qui porte ses titres, tous les 1024 octets : chacun doit être retiré sans rompre l'enchaînement */
    station("RFM, avec le titre en cours dans le flux", "http://stream.rfm.fr/rfm.mp3", false, 20);
    CHECK(titles >= 1 && title[0]);
    printf("\n-- la première station trouvée pour « fip » : %s\n", found_url);
    int first = listen(found_url, strstr(found_url, ".aac") != NULL, 6);
    CHECK(info.seen == 1 && first >= 0 && au.bytes > 20000);

    /* --- ce qui ne se lit pas --- */
    printf("\n-- un flux HLS : une liste de morceaux, pas un flux direct\n");
    listen("https://stream.radiofrance.fr/fip/fip_hifi.m3u8", true, 3);
    CHECK(info.seen == 2 && !strcmp(info.err, "FORMAT") && au.bytes == 0);
    printf("\n-- une adresse qui n'existe pas\n");
    TickType_t t0 = xTaskGetTickCount();
    listen("https://icecast.radiofrance.fr/cette-station-n-existe-pas.mp3", false, 3);
    CHECK(info.seen == 2 && !strcmp(info.err, "FILE") && au.bytes == 0 && xTaskGetTickCount() - t0 < pdMS_TO_TICKS(15000));
    printf("\n-- une page web à la place d'un flux\n");
    listen("https://www.radiofrance.fr/", false, 3);
    CHECK(info.seen == 2 && !strcmp(info.err, "FORMAT") && au.bytes == 0);
    printf("\n-- une adresse dont un morceau s'est perdu\n");
    audio_reset(false);
    info.seen = 0;
    ask("https://icecast.radiofrance.fr/franceinter-midfi.mp3?un-morceau-de-plus-pour-en-faire-deux", true);
    vTaskDelay(pdMS_TO_TICKS(1500));
    CHECK(info.seen == 2 && !strcmp(info.err, "GONE") && au.bytes == 0);

    /* --- pause : la radio ne prend plus rien, le serveur finit par raccrocher ; à la reprise, le
     * flux doit revenir de lui-même --- */
    printf("\n-- France Inter, puis 50 s de pause, puis la reprise\n");
    first = listen("https://icecast.radiofrance.fr/franceinter-midfi.mp3", false, 6);
    CHECK(info.seen == 1 && first >= 0);
    au.want = false;
    uint32_t before = au.bytes;
    vTaskDelay(pdMS_TO_TICKS(50000));
    printf("   pendant la pause : %" PRIu32 " octets de plus\n", au.bytes - before);
    CHECK(au.bytes - before < 200000);
    before = au.bytes;
    uint32_t frames = au.frames;
    au.want = true;
    vTaskDelay(pdMS_TO_TICKS(25000));
    printf("   après la reprise : %" PRIu32 " octets et %" PRIu32 " trames en 25 s, %" PRIu32 " rupture(s)\n", au.bytes - before,
           au.frames - frames, au.breaks);
    CHECK(info.seen == 1 && au.bytes - before > 250000 && au.frames - frames > 600 && au.breaks <= 2);

    /* --- arrêt : plus rien ne vient, et la mémoire est rendue --- */
    printf("\n-- arrêt\n");
    say("RP STOP");
    vTaskDelay(pdMS_TO_TICKS(3000));
    before = au.bytes;
    vTaskDelay(pdMS_TO_TICKS(3000));
    CHECK(au.bytes == before);
    memory("à la fin");
    size_t heap1 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL), ext1 = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    printf("   depuis la première liste : %d octets de mémoire interne, %d de mémoire externe\n", (int)heap1 - (int)heap0,
           (int)ext1 - (int)ext0);
    CHECK((int)heap0 - (int)heap1 < 6000 && (int)ext0 - (int)ext1 < 6000);
    printf("\n== %d échec(s) ==\n", fails);
    vTaskDelay(portMAX_DELAY);
}
