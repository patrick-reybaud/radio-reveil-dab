/* Banc d'essai : le vrai serveur web du module (update.c, sonscat.c) sur un ESP32 émulé, joint depuis
 * le Mac par la carte réseau de QEMU. Ce fichier tient lieu du reste du module (liaison, Wi-Fi,
 * Bluetooth, replay) et de la radio : une radio simulée qui range les sons en mémoire et répond par
 * les messages de la vraie (firmware/App/audio/sons.h), à son rythme, depuis une autre tâche.
 *
 * essai.sh interroge le serveur avec curl ; la commande « POST /banc/fin » lui rend le compte des
 * anomalies vues d'ici (message trop long pour la liaison, pile du serveur). */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "bt.h"
#include "bug.h"
#include "board.h"
#include "btlink_proto.h"
#include "esp_eth.h"
#include "esp_eth_mac_openeth.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "link.h"
#include "majnet.h"
#include "memoire.h"
#include "net.h"
#include "nvs_flash.h"
#include "btlink_flux.h"
#include "replay.h"
#include "soc/soc.h"
#include "soc/timer_group_reg.h"
#include "esp_timer.h"
#include "synchro.h"
#include "tele.h"
#include "traces.h"
#include "update.h"

#define SLOTS 8
#define MAX_BYTES (8u * 1024u * 1024u)
#define NAME 31

static int fails;
static QueueHandle_t to_radio;          /* messages du module, traités par la tâche « radio » */

/* ---------------------------------------------------------------- la radio */

static struct {
    bool used;
    uint32_t size;
    char name[NAME];
} cat[SLOTS];
static char next_name[NAME], ft_err[BL_MSG_MAX];
static uint32_t rx_size, rx_got, rx_crc;
static int rx_slot = -1;
static bool rx_mp3;
static uint8_t head[4];
static bool radio_old;                  /* radio d'avant la version 0.14.0 : elle ne répond pas */
static bool radio_mute;                 /* demandé par l'essai (clé « radio-muette-1 ») */
static bool journal_absent;             /* de même (« journal-absent-1 ») : sa mémoire externe ne répond pas */

/* Journal de la radio simulée : trois blocs, numéros 7 à 9, le dernier rempli à 40 000 octets. Des
 * lignes de 64 octets, et deux octets de flash effacée (0xFF) tous les 4 096 : lancer.sh refait le
 * même calcul pour comparer. */
#define J_FIRST 7u
#define J_LAST 9u
#define J_FILL 40000u
#define J_CAP 131056u
#define J_PIECE 16384u

static uint8_t journal_byte(uint32_t seq, uint32_t pos)
{
    static char line[72];
    static uint32_t have_seq, have_line = UINT32_MAX;
    if (pos % 4096u == 100u || pos % 4096u == 101u)
        return 0xFF;
    if (seq != have_seq || pos / 64u != have_line) {
        have_seq = seq;
        have_line = pos / 64u;
        int n = snprintf(line, sizeof line, "2026-12-25 14:00:00.000 %c %c banc: bloc %lu ligne %05lu ", have_line % 3 ? 'R' : 'M',
                         "IWE"[have_line % 7 % 3], (unsigned long)seq, (unsigned long)have_line);
        memset(line + n, '.', 63 - n);
        line[63] = '\n';
    }
    return (uint8_t)line[pos % 64u];
}

static void answer(const char *fmt, ...)
{
    char m[BL_MSG_MAX + 1];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(m, sizeof m, fmt, ap);
    va_end(ap);
    printf("   radio → %s\n", m);
    /* comme la boucle des commandes du module (main.c) */
    if (!traces_command(m) && !tele_command(m, (uint32_t)(esp_timer_get_time() / 1000)) && !update_sons_command(m))
        synchro_command(m);
}

/* Télécommande (telctl.c de la radio) : son état, redit en entier à « TEL ? » et après chaque ordre ; ses
 * touches et ses stations à « TEL LIST ». Une station porte des guillemets et une balise : la page les
 * reçoit en JSON. */
static struct { int mode, vol, at; } tel = {1, 30, 2};
static const struct { unsigned sid; const char *name; } tel_st[] = {
    {0xF224, "FIP"}, {0xF202, "FRANCE CULTURE"}, {0xF201, "FRANCE INTER"}, {0xF203, "FRANCE MUSIQUE"}, {0x1234, "Radio \"Guillemets\" & <b>"}};
#define TEL_N ((int)(sizeof tel_st / sizeof tel_st[0]))

static void tel_state(void)
{
    answer("TEL E %d %d 90 %c %X %d B00B", tel.mode, tel.vol, tel.mode ? 'D' : '-', tel.mode ? tel_st[tel.at].sid : 0, TEL_N);
    answer("TEL N %s", tel.mode ? tel_st[tel.at].name : "");
    answer("TEL T %s", tel.mode ? "Le 7/9.30 avec les invités de la" : "");
    answer("TEL U %s", tel.mode ? "matinale" : "");
}

static void tel_message(const char *a)
{
    int n;
    unsigned sid;
    if (!strcmp(a, "W"))
        return;                             /* la page regarde encore : rien à redire */
    if (!strcmp(a, "LIST")) {
        for (int i = 1; i <= 8; i++)
            answer("TEL K %d %s", i, i == 1 ? "D FRANCE INTER" : i == 4 ? "W Radio Meuh" : "- ");
        for (int i = 0; i < TEL_N; i++) {
            answer("TEL S %d %X %s", i, tel_st[i].sid, tel_st[i].name);
            if (i % 4 == 3)
                vTaskDelay(pdMS_TO_TICKS(50));      /* quatre messages par tour de l'interface */
        }
        answer("TEL L %d", TEL_N);
        return;
    }
    if (!strcmp(a, "ON"))
        tel.mode = 1;
    else if (!strcmp(a, "OFF"))
        tel.mode = 0;
    else if (!strcmp(a, "VOL+") || !strcmp(a, "VOL-"))
        tel.vol += a[3] == '+' ? (tel.vol < 90 ? 2 : 0) : (tel.vol >= 2 ? -2 : 0);
    else if (sscanf(a, "VOL %d", &n) == 1)
        tel.vol = n > 90 ? 90 : n;
    else if (!strcmp(a, "NEXT"))
        tel.at = (tel.at + 1) % TEL_N;
    else if (!strcmp(a, "PREV"))
        tel.at = (tel.at + TEL_N - 1) % TEL_N;
    else if (sscanf(a, "SID %x", &sid) == 1) {
        for (int i = 0; i < TEL_N; i++)
            if (tel_st[i].sid == sid) {
                tel.at = i;
                tel.mode = 1;
            }
    }
    tel_state();
}

/* Poste et enceinte (duoctl.c de la radio) : son état après chaque demande. L'enceinte se détache et
 * revient avec les clés « enceinte-absente » et « enceinte-revient ». */
static struct { int phase, mode, retard, poste, enceinte, mesure, np, ne; } duo = {1, 0, 350, 0, 0, 0, 0, 0};

static void duo_state(void)
{
    if (duo.np > 0)         /* radio d'avant la version 0.18.2 : elle ne dit pas les niveaux des bips */
        answer("SYNC ETAT %d %d %d %d %d %d", duo.phase, duo.mode, duo.retard, duo.poste, duo.enceinte, duo.mesure);
    else
        answer("SYNC ETAT %d %d %d %d %d %d %d %d", duo.phase, duo.mode, duo.retard, duo.poste, duo.enceinte, duo.mesure, duo.np, duo.ne);
}

static void duo_message(const char *a)
{
    int n, np = -125, ne = -125;
    if (sscanf(a, "BIPS %d %d %d", &n, &np, &ne) >= 1 || sscanf(a, "ESSAI %d", &n) == 1) {
        if (n && !duo.phase) {
            answer("SYNC ERR ENCEINTE");
        } else if (n == 28) {
            answer("SYNC ERR VEILLE");      /* poste en veille : de même */
        } else if (n == 29) {
            answer("SYNC ERR SON");         /* la radio n'est pas à 48 kHz : demandé par l'essai */
        } else {
            duo_state();                    /* un changement annoncé juste avant : pas la réponse aux bips */
            vTaskDelay(pdMS_TO_TICKS(60));
            duo.phase = duo.phase ? n ? 2 : 1 : 0;
            duo.np = n == 27 ? 1 : n ? np : 0;
            duo.ne = n ? ne : 0;
        }
    } else if (sscanf(a, "REGLE %d %d %d %d", &duo.retard, &duo.poste, &duo.enceinte, &duo.mesure) == 4) {
        duo.retard = (duo.retard + 2) / 5 * 5;
    } else {
        sscanf(a, "MODE %d", &duo.mode);
    }
    vTaskDelay(pdMS_TO_TICKS(20));
    duo_state();
}

/* « JRN GET <n> <bloc> <position> » : l'annonce, puis les octets par le flux de la liaison, en
 * paquets de 944 octets. Le premier paquet part deux fois et le troisième arrive avant le deuxième :
 * le vrai receveur du module doit s'en accommoder. */
static void journal_get(const char *args)
{
    static uint8_t zone[BL_PCM_BYTES];
    unsigned id = 0;
    unsigned long seq = 0, off = 0;
    sscanf(args, "%u %lu %lu", &id, &seq, &off);
    if (seq < J_FIRST || seq > J_LAST) {
        answer("JRN ERR %u absent %u %u", id, J_FIRST, J_LAST);
        return;
    }
    uint32_t len = seq == J_LAST ? J_FILL : J_CAP;
    uint32_t total = off >= len ? 0 : len - off < J_PIECE ? len - off : J_PIECE;
    answer("JRN GO %u %lu %lu %u %u", id, (unsigned long)total, (unsigned long)len, J_FIRST, J_LAST);
    /* Morceaux dans l'ordre 0, 0, 2, 1, 2, 3… */
    uint32_t chunks = (total + (uint32_t)BL_LOG_MAX - 1u) / (uint32_t)BL_LOG_MAX;
    for (uint32_t step = 0;; step++) {
        uint32_t chunk = step < 2 ? 0 : step == 2 ? 2 : step == 3 ? 1 : step - 2;
        if (chunk >= chunks) {
            if (step >= 4)
                break;
            continue;
        }
        uint32_t at = chunk * (uint32_t)BL_LOG_MAX;
        uint32_t n = total - at < (uint32_t)BL_LOG_MAX ? total - at : (uint32_t)BL_LOG_MAX;
        /* `base` : ce que la radio tient pour remis ; rien encore quand le morceau 2 part trop tôt */
        bl_log_t h = {.session = (uint16_t)id, .len = (uint16_t)n, .offset = at, .base = step == 2 ? 0 : at};
        memcpy(zone, &h, sizeof h);
        for (uint32_t i = 0; i < n; i++)
            zone[sizeof h + i] = journal_byte((uint32_t)seq, (uint32_t)off + at + i);
        traces_rx(zone);
        vTaskDelay(pdMS_TO_TICKS(4));       /* un échange de la liaison quand elle va vite */
    }
}


/* La radio déclare un bug, comme le fait bugctl.c : le titre en morceaux de 40 octets au plus, puis de
 * quoi vérifier qu'il est arrivé entier. Les commandes vont au module comme par sa boucle (main.c). */
static char BUG_TITLE[96];
static int bug_count;

/* `again` : le même titre que la fois d'avant (la radio n'a pas reçu l'issue et redemande) ; sinon un
 * titre neuf, numéroté */
static void declare_bug(bool again)
{
    char m[BL_MSG_MAX];
    if (!again)
        snprintf(BUG_TITLE, sizeof BUG_TITLE, "Le réveil n'a pas sonné : écran noir, « essai » et \\ \"guillemets\" (%d)", ++bug_count);
    size_t len = strlen(BUG_TITLE);
    for (size_t at = 0; at < len;) {
        size_t n = len - at < 40 ? len - at : 40;
        while (n > 1 && at + n < len && ((unsigned char)BUG_TITLE[at + n] & 0xC0) == 0x80)
            n--;
        snprintf(m, sizeof m, "BUG %c %.*s", at ? '+' : 'T', (int)n, BUG_TITLE + at);
        printf("   radio → %s\n", m);
        bug_command(m);
        at += n;
    }
    snprintf(m, sizeof m, "BUG GO %u %04x", (unsigned)len, bl_crc16((const uint8_t *)BUG_TITLE, len));
    printf("   radio → %s\n", m);
    bug_command(m);
}

static void radio_task(void *arg)
{
    char m[BL_MSG_MAX];
    for (;;) {
        xQueueReceive(to_radio, m, portMAX_DELAY);
        if (!strncmp(m, "@BUG", 4)) {           /* demandé par l'essai (clés « bug-du-banc », « bug-encore-1 ») */
            declare_bug(m[4] == '+');
            continue;
        }
        if (radio_old || radio_mute)
            continue;
        vTaskDelay(pdMS_TO_TICKS(30));          /* un échange de la liaison */
        if (!strncmp(m, "SON NOM ", 8)) {
            strlcpy(next_name, m + 8, sizeof next_name);
        } else if (!strcmp(m, "SON ?")) {
            int n = 0;
            for (int i = 0; i < SLOTS; i++)
                if (cat[i].used) {
                    answer("SON = %d %lu %s", i, (unsigned long)cat[i].size, cat[i].name);
                    vTaskDelay(pdMS_TO_TICKS(10));
                    n++;
                }
            answer("SON FIN %d %d %lu", n, SLOTS, (unsigned long)MAX_BYTES);
        } else if (!strncmp(m, "SYNC ", 5)) {
            duo_message(m + 5);
        } else if (!strncmp(m, "TEL ", 4)) {
            tel_message(m + 4);
        } else if (!strcmp(m, "JRN ?")) {
            if (journal_absent)
                answer("JRN = -");
            else
                answer("JRN = %u %u %u %u", J_FIRST, J_LAST, J_FILL, J_CAP);
        } else if (!strncmp(m, "JRN GET ", 8)) {
            journal_get(m + 8);
        } else if (!strcmp(m, "ETAT ?")) {
            static const char *etat[] = {"version 0.15.0", "compile Dec 25 2026 12:00:00", "heure 2026-12-25 14:03:22",
                                         "marche 86400", "reset mise sous tension", "source DAB+", "ecoute FRANCE INTER",
                                         "volume 12", "tuner présent (version 10)", "telephone aucun",
                                         "enceinte Enceinte \"du salon\"", "tas 61234", "tas_min 40210", "sons 3/8",
                                         "liaison 123456 paquets, 2 erreurs", "mem_ext présente", "traces 812 lignes, 0 perdues"};
            for (unsigned i = 0; i < sizeof etat / sizeof etat[0]; i++) {
                answer("ETAT = %s", etat[i]);
                if (i % 8 == 7)
                    vTaskDelay(pdMS_TO_TICKS(100));     /* la file de la radio : huit messages par échange lent */
            }
            answer("ETAT FIN %u", (unsigned)(sizeof etat / sizeof etat[0]));
        } else if (!strncmp(m, "SON DEL ", 8)) {
            int i = atoi(m + 8);
            if (i >= 0 && i < SLOTS) {
                cat[i].used = false;
                answer("SON DEL OK %d", i);
            } else {
                answer("SON DEL ERR %d", i);
            }
        }
    }
}

void link_event(const char *fmt, ...)
{
    char m[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(m, sizeof m, fmt, ap);
    va_end(ap);
    printf("   radio ← %s%s\n", m, n >= BL_MSG_MAX ? "   (TROP LONG)" : "");
    fails += n >= BL_MSG_MAX;
    m[BL_MSG_MAX - 1] = 0;
    xQueueSend(to_radio, m, 0);
}
bool link_event_room(unsigned n) { return true; }
bool link_is_up(void) { return true; }
esp_err_t link_file_begin(uint32_t size) { return ESP_ERR_TIMEOUT; }

esp_err_t link_file_begin_sound(uint32_t size)
{
    vTaskDelay(pdMS_TO_TICKS(80));              /* « SON NOM » puis « FILE SON » : deux échanges */
    ft_err[0] = 0;
    rx_slot = -1;
    if (radio_old)
        return ESP_ERR_TIMEOUT;
    if (size < 2048 || size > MAX_BYTES) {
        strcpy(ft_err, "ERR taille");
        return ESP_FAIL;
    }
    for (int i = SLOTS - 1; i >= 0; i--) {
        if (!cat[i].used)
            rx_slot = i;
        else if (!strcmp(cat[i].name, next_name)) {
            strcpy(ft_err, "ERR nom deja pris");
            return ESP_FAIL;
        }
    }
    if (rx_slot < 0) {
        strcpy(ft_err, "ERR plein");
        return ESP_FAIL;
    }
    rx_size = size;
    rx_got = rx_crc = 0;
    printf("   radio : « FILE SON %lu », « %s », emplacement %d\n", (unsigned long)size, next_name, rx_slot);
    return ESP_OK;
}

esp_err_t link_file_write(const uint8_t *d, size_t n)
{
    if (!rx_got && n >= 4)
        memcpy(head, d, 4);
    rx_crc = bl_crc32(rx_crc, d, n);
    rx_got += n;
    /* débit de la vraie liaison, au plus : 250 ko/s */
    vTaskDelay(pdMS_TO_TICKS(n / 250 + 1));
    return ESP_OK;
}

esp_err_t link_file_end(uint32_t crc)
{
    rx_mp3 = !memcmp(head, "ID3", 3) || (head[0] == 0xFF && (head[1] & 0xE0) == 0xE0);
    bool ok = rx_slot >= 0 && rx_got == rx_size && crc == rx_crc;
    printf("   radio : %lu octets sur %lu, CRC %s, %s\n", (unsigned long)rx_got, (unsigned long)rx_size, ok ? "bon" : "FAUX",
           rx_mp3 ? "MP3" : "pas un MP3");
    if (!ok) {
        strcpy(ft_err, rx_got == rx_size ? "ERR crc" : "ERR incomplet");
        return ESP_FAIL;
    }
    if (!rx_mp3) {
        strcpy(ft_err, "ERR pas un MP3");
        return ESP_FAIL;
    }
    cat[rx_slot].used = true;
    cat[rx_slot].size = rx_size;
    strlcpy(cat[rx_slot].name, next_name, sizeof cat[rx_slot].name);
    rx_slot = -1;
    return ESP_OK;
}
void link_file_abort(void) { printf("   radio : « FILE ABORT »\n"); rx_slot = -1; }
/* comme la vraie liaison : ce qui suit « FILE » */
const char *link_file_error(void) { return ft_err[0] ? ft_err + 4 : ""; }
uint32_t link_file_done(void) { return rx_got; }

/* ---------------------------------------------------------------- le reste du module */

static char ip[16], rf_key[64];
static SemaphoreHandle_t have_ip;
static int holds;
bool bt_started(void) { return true; }
bool bt_is_on(void) { return true; }
int bt_speaker_volume(void) { return 127; }
uint32_t replay_net_hold_left(void) { return 14u * 60000u; }
const char *board_codec_state(void) { return ""; }
/* Écoute des micros du module (update.c, « GET /micro.wav ») : aucune à la première demande, puis un
 * faux enregistrement de 3000 octets, en-tête compris, dont chaque octet dit sa place */
static int wav_asked;
size_t micro_wav_size(void) { return wav_asked++ ? 3000 : 0; }
size_t micro_wav_read(size_t pos, uint8_t *out, size_t max)
{
    size_t n = pos >= 3000 ? 0 : 3000 - pos < max ? 3000 - pos : max;
    for (size_t i = 0; i < n; i++)
        out[i] = pos + i < 4 ? (uint8_t)"RIFF"[pos + i] : (uint8_t)((pos + i) * 7u);
    return n;
}
const char *net_ip(void) { return ip; }
const char *net_ssid(void) { return "QEMU"; }
bool net_has_creds(void) { return true; }
bool net_updating(void) { return false; }
bool net_update_start(void) { return true; }
net_result_t net_up(uint32_t ms) { return ip[0] ? NET_OK : NET_UNREACHABLE; }
void net_announce_old(void) {}
void replay_net_watch(void) {}
void replay_net_used(void) {}
void replay_net_hold(uint32_t ms) { holds++; }
bool replay_key_set(const char *k)
{
    /* Trois clés qui commandent le banc. La dernière arrête le module sur une erreur, dans la tâche du
     * serveur : au démarrage suivant, ses traces doivent dire où et pourquoi. */
    if (!strcmp(k, "radio-muette-1"))
        radio_mute = true;
    else if (!strcmp(k, "radio-revient-1"))
        radio_mute = false;
    else if (!strcmp(k, "journal-absent-1"))
        journal_absent = true;
    else if (!strcmp(k, "journal-revient-1"))
        journal_absent = false;
    else if (!strcmp(k, "enceinte-absente"))
        duo.phase = 0;
    else if (!strcmp(k, "enceinte-revient"))
        duo.phase = 1;
    else if (!strcmp(k, "bug-du-banc"))
        xQueueSend(to_radio, "@BUG", 0);        /* la radio déclare un bug : radio_task */
    else if (!strcmp(k, "bug-encore-1"))
        xQueueSend(to_radio, "@BUG+", 0);       /* … le même une seconde fois */
    else if (!strcmp(k, "plantage-du-banc")) {
        ESP_LOGW("banc", "plantage demandé par l'essai");
        /* QEMU ne remet pas à zéro le temporisateur d'esp_timer au redémarrage qui suit un arrêt sur
         * erreur : son interruption, restée levée, arrêterait le démarrage suivant avant app_main. La
         * vraie puce le remet à zéro. On le coupe donc ici, juste avant l'arrêt. */
        REG_WRITE(TIMG_LACTCONFIG_REG(0), 0);
        REG_WRITE(TIMG_INT_ENA_TIMERS_REG(0), 0);
        REG_WRITE(TIMG_INT_CLR_TIMERS_REG(0), 0xF);
        *(volatile int *)4 = 1;
    }
    strlcpy(rf_key, k, sizeof rf_key);
    return true;
}
void replay_key_check(void) {}
const char *replay_key_text(void) { return rf_key[0] ? "enregistrée" : "absente"; }
void majnet_prove(void) {}

/* Comme majnet.c : une tâche de 8 Ko, créée à la première demande, un travail à la fois. C'est dans
 * elle que bug.c parle à GitHub ; le bilan dit ce qu'il reste de sa pile. */
typedef struct {
    void (*fn)(void *arg);
    void *arg;
} maj_job_t;
static QueueHandle_t maj_q;
static volatile bool maj_busy;

static void maj_task(void *arg)
{
    maj_job_t j;
    for (;;) {
        xQueueReceive(maj_q, &j, portMAX_DELAY);
        j.fn(j.arg);
        maj_busy = false;
    }
}

bool majnet_run(void (*fn)(void *arg), void *arg)
{
    maj_job_t j = {fn, arg};
    if (maj_busy)
        return false;
    if (!maj_q) {
        maj_q = xQueueCreate(1, sizeof j);
        if (xTaskCreate(maj_task, "maj", 8192, NULL, 4, NULL) != pdPASS)
            return false;
    }
    maj_busy = true;
    return xQueueSend(maj_q, &j, 0) == pdTRUE;
}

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

void app_main(void)
{
    traces_init();
    ESP_LOGI("banc", "banc de la page de configuration : traces du module");
    /* une ligne écrite en trois fois, comme le fait la bibliothèque Wi-Fi d'ESP-IDF : le journal n'en
     * garde qu'une */
    esp_log_write(ESP_LOG_INFO, "wifi", "I (%lu) wifi:", (unsigned long)esp_log_timestamp());
    esp_log_write(ESP_LOG_INFO, "wifi", "morceaux %s", "recollés");
    esp_log_write(ESP_LOG_INFO, "wifi", "\n");
    have_ip = xSemaphoreCreateBinary();
    to_radio = xQueueCreate(16, BL_MSG_MAX);
    nvs_flash_init();
    memoire_init();
    printf("\n== banc de la page de configuration ==\n");
    xTaskCreate(radio_task, "radio", 4096, NULL, 4, NULL);
    network();
    printf("adresse %s\n", ip);
    if (!update_web_start() || !update_web_on()) {
        printf("ÉCHEC  le serveur ne démarre pas\n");
        vTaskDelay(portMAX_DELAY);
    }
    printf("PRÊT\n");
    /* Compte rendu régulier : anomalies vues d'ici, marge de la pile du serveur, mémoire. essai.sh lit
     * la dernière ligne « bilan ». Une ligne « radio ancienne » sur la console fait taire la radio. */
    for (int s = 0;; s++) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        radio_old = s >= 0 && cat[SLOTS - 1].used && !strcmp(cat[SLOTS - 1].name, "radio ancienne");
        TaskHandle_t h = xTaskGetHandle("httpd");
        TaskHandle_t mj = xTaskGetHandle("maj");
        if (mj)
            printf("tâche maj : %u octets de pile en marge\n", (unsigned)uxTaskGetStackHighWaterMark(mj));
        memoire_poll();
        printf("bilan : %d anomalie(s), pile du serveur %u octets de marge, mémoire libre au plus bas %u, gardes %d\n", fails,
               h ? (unsigned)uxTaskGetStackHighWaterMark(h) : 0, (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
               holds);
    }
}
