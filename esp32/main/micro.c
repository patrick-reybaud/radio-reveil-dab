#include "micro.h"

#include <stdio.h>
#include <string.h>

#include "board.h"
#include "bt.h"
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "ecoute.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "link.h"

static const char *TAG = "micro";

/* Bus I2S du codec, interne au module ESP32-A1S (variante « v1 », celle des cartes du projet : le bus de
 * commande du codec y est sur IO33 et IO32, board.c). Aucune de ces broches ne sert à la liaison avec la
 * radio. IO0 est aussi la broche de démarrage : elle n'est prise que le temps de l'écoute. */
#define PIN_MCLK GPIO_NUM_0
#define PIN_BCLK GPIO_NUM_27
#define PIN_WS GPIO_NUM_25
#define PIN_DIN GPIO_NUM_35

#define MAX_N (ECOUTE_MAX_MS * ECOUTE_FE / 1000u)
#define REVEIL_MS 500u          /* référence de tension, polarisation des micros : le temps de se poser (300 ms
                                 * ne suffisaient pas à la première écoute : journal du 27/12/2026) */
#define DUREE_MIN_MS 400u
#define PAQUET 256u             /* trames lues à la fois */
#define PILE 5120
/* Mémoire interne à laisser libre pour commencer une écoute : sa tâche et le pilote I2S en prennent 11 Ko, et
 * le Bluetooth, le Wi-Fi et la page n'en ont parfois qu'une dizaine (memoire.h) ; à zéro, plus rien ne s'ouvre */
#define INTERNE_MIN (24u * 1024u)

/* Une écoute à la fois : demandée par la tâche des commandes, faite par une tâche qui ne vit que ce temps */
static volatile bool busy;
static struct {
    unsigned dur, min, max;
    unsigned bip;               /* durée du balayage que la radio va jouer, en ms */
    bool dit;                   /* elle l'a dite : « MIC PRET » la lui répète */
} job;
/* Dernière écoute : voie gauche puis voie droite, `rec_n` échantillons chacune ; en mémoire externe */
static int16_t *rec;
static volatile size_t rec_n;
static volatile uint32_t trous;     /* paquets du bus I2S perdus pendant l'écoute (tâche en retard) */
static uint8_t voie_ok;         /* voie qui a entendu les deux bips la dernière fois : 0 gauche, 1 droite */
/* Son manqué vers l'enceinte (bt_speaker_gaps) au début de l'écoute, à sa fin, et à la fin du calcul */
static uint32_t trou_s[3], trou_l[3];
static volatile bool annule;    /* la radio n'a pas joué son bip, ou l'a coupé : rien à tirer de cette écoute */

/* En mémoire externe seulement : l'interne manque déjà au Bluetooth et au Wi-Fi (memoire.h) */
static void *prendre(size_t n)
{
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
}

/* Le pilote jette le plus ancien paquet quand la tâche ne lit pas assez vite : un trou dans l'écoute, qui
 * raccourcirait le retard mesuré sans rien dire. Compté, et l'écoute est alors rejetée. */
static bool IRAM_ATTR perdu(i2s_chan_handle_t h, i2s_event_data_t *e, void *ctx)
{
    (void)h, (void)e, (void)ctx;
    trous++;
    return false;
}

static const ecoute_mem_t MEM = {prendre, heap_caps_free};

/* « -25,1 » : les traces n'ont pas de nombres à virgule */
static const char *dixiemes(char *buf, size_t size, int v)
{
    snprintf(buf, size, "%s%d,%d", v < 0 ? "-" : "", (v < 0 ? -v : v) / 10, (v < 0 ? -v : v) % 10);
    return buf;
}

/* Enregistre `n` trames dans `rec`. NULL, ou ce qui a manqué. */
static const char *enregistre(size_t n)
{
    i2s_chan_handle_t rx = NULL;
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    cc.dma_frame_num = PAQUET;
    const i2s_std_config_t sc = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(ECOUTE_FE),      /* horloge maître : 256 × 16 kHz */
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {.mclk = PIN_MCLK, .bclk = PIN_BCLK, .ws = PIN_WS, .dout = I2S_GPIO_UNUSED, .din = PIN_DIN},
    };
    const char *err = NULL;
    int16_t *paquet = rec + 2u * MAX_N;     /* à la suite des deux voies, en mémoire externe aussi */
    size_t got;
    const i2s_event_callbacks_t cb = {.on_recv_q_ovf = perdu};
    if (i2s_new_channel(&cc, NULL, &rx) != ESP_OK)
        return "le pilote I2S ne s'installe pas";
    if (i2s_channel_init_std_mode(rx, &sc) != ESP_OK || i2s_channel_register_event_callback(rx, &cb, NULL) != ESP_OK ||
        i2s_channel_enable(rx) != ESP_OK) {
        err = "le bus I2S ne démarre pas";
    } else {
        /* l'horloge tourne : le codec peut se réveiller */
        if (!board_codec_listen())
            err = "le codec ne répond pas";
        /* ce qu'il donne pendant qu'il se pose n'est pas gardé */
        for (size_t left = REVEIL_MS * ECOUTE_FE / 1000u; !err && left;) {
            size_t k = left < PAQUET ? left : PAQUET;
            if (i2s_channel_read(rx, paquet, k * 4u, &got, 300) != ESP_OK || got != k * 4u)
                err = "le codec ne donne pas de son";
            left -= k;
        }
        trous = 0;
        bt_speaker_gaps(&trou_s[0], &trou_l[0]);
        /* (une radio d'avant la version 0.20.0 attend « MIC PRET » tout court ; les suivantes vérifient que
         * le module cherchera bien le bip qu'elles jouent) */
        if (!err && job.dit)
            link_event("MIC PRET %u", job.bip);
        else if (!err)
            link_event("MIC PRET");
        for (size_t at = 0; !err && at < n;) {
            size_t k = n - at < PAQUET ? n - at : PAQUET;
            if (i2s_channel_read(rx, paquet, k * 4u, &got, 300) != ESP_OK || got != k * 4u) {
                err = "le codec ne donne plus de son";
                break;
            }
            for (size_t i = 0; i < k; i++) {
                rec[at + i] = paquet[2 * i];
                rec[MAX_N + at + i] = paquet[2 * i + 1];
            }
            at += k;
        }
        bt_speaker_gaps(&trou_s[1], &trou_l[1]);
        board_codec_sleep();
        i2s_channel_disable(rx);
        if (!err && trous)
            err = "du son a été perdu pendant l'écoute";
    }
    i2s_del_channel(rx);
    /* les broches rendues : plus d'horloge sur la carte hors des écoutes */
    gpio_reset_pin(PIN_MCLK);
    gpio_reset_pin(PIN_BCLK);
    gpio_reset_pin(PIN_WS);
    return err;
}

static void tache(void *arg)
{
    (void)arg;
    size_t n = (size_t)job.dur * ECOUTE_FE / 1000u;
    char a[16], b[16], c[16], d[16];
    rec_n = 0;                  /* la page n'a plus rien à lire pendant qu'on écrit */
    if (!rec)
        rec = prendre((2u * MAX_N + 2u * PAQUET) * sizeof rec[0]);
    const char *err = rec ? enregistre(n) : "pas de mémoire pour l'enregistrement";
    if (err) {
        ESP_LOGW(TAG, "écoute impossible : %s", err);
        link_event(!rec ? "MIC ERR MEMOIRE 0 0 0 0" : trous ? "MIC ERR TROU 0 0 0 0" : "MIC ERR CODEC 0 0 0 0");
    } else {
        /* La voie qui a entendu les deux bips la dernière fois (sur le poste du 27/12/2026 : la droite, entrée 2),
         * puis l'autre si elle ne les y entend pas. Une seule analyse dans le cas ordinaire. */
        ecoute_t r, r2;
        int voie = voie_ok, autre = -1;
        int64_t t0 = esp_timer_get_time();
        ecoute_analyse(rec + (voie ? MAX_N : 0), n, job.min, job.max, job.bip, &MEM, &r);
        if (r.raison != ECOUTE_OK && r.raison != ECOUTE_MEMOIRE) {
            autre = !voie;
            ecoute_analyse(rec + (autre ? MAX_N : 0), n, job.min, job.max, job.bip, &MEM, &r2);
            if (r2.raison == ECOUTE_OK || (r.raison == ECOUTE_MUET && r2.raison != ECOUTE_MUET) ||
                (r.raison == ECOUTE_POSTE && r2.raison == ECOUTE_ENCEINTE)) {
                ecoute_t t = r;
                r = r2;
                r2 = t;
                voie = autre;
                autre = !voie;
            }
        }
        if (r.raison == ECOUTE_OK)
            voie_ok = (uint8_t)voie;
        unsigned ms = (unsigned)((esp_timer_get_time() - t0) / 1000);
        bt_speaker_gaps(&trou_s[2], &trou_l[2]);
        rec_n = n;
        if (annule) {
            ESP_LOGI(TAG, "écoute de %u ms annulée par la radio (%s, bip du poste à %u ms)", job.dur, ecoute_mot(r.raison), r.ms_poste);
        } else if (r.raison == ECOUTE_OK) {
            link_event("MIC OK %ld %d %d %d %d %d %u", (long)r.retard, r.niv_poste, r.niv_enceinte, r.net_poste, r.net_enceinte, r.fond,
                       (unsigned)r.sature);
        } else {
            link_event("MIC ERR %s %d %d %d %u", ecoute_mot(r.raison), r.niv_poste, r.net_poste, r.net_enceinte, (unsigned)r.sature);
        }
        /* deux lignes courtes : le journal coupe les lignes longues (« analys… », journal du 27/12/2026) */
        if (!annule) {
            ESP_LOGI(TAG, "écoute %u ms, bip de %u ms, analyse %u ms, micro %s : %s%s, retard %s ms", job.dur, job.bip, ms, voie ? "droit (entrée 2)" : "gauche (entrée 1)",
                     ecoute_mot(r.raison), r.sature == 1 ? ", poste saturé" : r.sature == 2 ? ", enceinte saturée" : r.sature ? ", les deux saturés" : "",
                     dixiemes(a, sizeof a, (int)r.retard));
            ESP_LOGI(TAG, "  poste %s dB (net %d) à %u ms, enceinte %s dB (net %d), fond %s dB, crête %d dB", dixiemes(b, sizeof b, r.niv_poste),
                     r.net_poste, r.ms_poste, dixiemes(c, sizeof c, r.niv_enceinte), r.net_enceinte, dixiemes(d, sizeof d, r.fond), r.crete / 10);
            if (autre >= 0)
                ESP_LOGI(TAG, "  micro %s : %s, poste net %d, enceinte net %d, crête %d dB", autre ? "droit" : "gauche", ecoute_mot(r2.raison),
                         r2.net_poste, r2.net_enceinte, r2.crete / 10);
            ESP_LOGI(TAG, "  enceinte pendant l'écoute : %lu trames de silence, %lu sautées ; pendant l'analyse : %lu, %lu",
                     (unsigned long)(trou_s[1] - trou_s[0]), (unsigned long)(trou_l[1] - trou_l[0]),
                     (unsigned long)(trou_s[2] - trou_s[1]), (unsigned long)(trou_l[2] - trou_l[1]));
        }
    }
    busy = false;
    vTaskDelete(NULL);
}

bool micro_command(const char *cmd)
{
    unsigned dur, min, max, bip = ECOUTE_BIP_AVANT_MS;
    if (strncmp(cmd, "MIC ", 4))
        return false;
    if (!strcmp(cmd, "MIC ANNULE")) {
        annule = true;          /* (sans écoute en cours : effacé par la prochaine demande) */
        return true;
    }
    int args = sscanf(cmd, "MIC ECOUTE %u %u %u %u", &dur, &min, &max, &bip);
    if (args < 3 || dur < DUREE_MIN_MS || dur > ECOUTE_MAX_MS || min > max || max > dur || bip < ECOUTE_BIP_MIN_MS ||
        bip > ECOUTE_BIP_MAX_MS) {
        link_event("MIC ERR ARG 0 0 0 0");
        return true;
    }
    if (busy) {
        link_event("MIC ERR OCCUPE 0 0 0 0");
        return true;
    }
    size_t libre = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (libre < INTERNE_MIN) {
        ESP_LOGW(TAG, "écoute refusée : %u octets de mémoire interne libres, il en faut %u", (unsigned)libre, INTERNE_MIN);
        link_event("MIC ERR MEMOIRE 0 0 0 0");
        return true;
    }
    ESP_LOGI(TAG, "écoute de %u ms demandée, %u octets de mémoire interne libres", dur, (unsigned)libre);
    busy = true;
    annule = false;
    job.dur = dur;
    job.min = min;
    job.max = max;
    job.bip = bip;
    job.dit = args >= 4;
    /* Sur le cœur des tâches ordinaires, sous elles : la liaison avec la radio et le Bluetooth passent devant */
    if (xTaskCreatePinnedToCore(tache, "micro", PILE, NULL, 3, NULL, 1) != pdPASS) {
        busy = false;
        ESP_LOGW(TAG, "écoute impossible : pas de mémoire pour sa tâche");
        link_event("MIC ERR MEMOIRE 0 0 0 0");
    }
    return true;
}

size_t micro_wav_size(void)
{
    size_t n = rec_n;
    return busy || !n ? 0 : 44u + n * 4u;
}

size_t micro_wav_read(size_t pos, uint8_t *out, size_t max)
{
    size_t n = rec_n, total = 44u + n * 4u, done = 0;
    if (busy || !n || pos >= total)
        return 0;
    if (pos < 44u) {
        uint8_t h[44];
        const uint32_t bytes = (uint32_t)(n * 4u), riff = 36u + bytes, fe = ECOUTE_FE, debit = ECOUTE_FE * 4u;
        memcpy(h, "RIFF", 4);
        memcpy(h + 4, &riff, 4);
        memcpy(h + 8, "WAVEfmt \x10\0\0\0\x01\0\x02\0", 16);     /* PCM, deux voies */
        memcpy(h + 24, &fe, 4);
        memcpy(h + 28, &debit, 4);
        memcpy(h + 32, "\x04\0\x10\0" "data", 8);                /* 4 octets par trame, 16 bits */
        memcpy(h + 40, &bytes, 4);
        done = 44u - pos < max ? 44u - pos : max;
        memcpy(out, h + pos, done);
        pos += done;
    }
    /* trames entrelacées, à partir des deux voies gardées l'une après l'autre */
    while (done + 2u <= max && pos < total) {
        size_t s = (pos - 44u) / 2u;        /* numéro de l'échantillon, voies confondues */
        int16_t v = rec[(s & 1u ? MAX_N : 0) + s / 2u];
        memcpy(out + done, &v, 2);
        done += 2u;
        pos += 2u;
    }
    return done;
}
