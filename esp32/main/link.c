#include "link.h"

#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "audio.h"
#include "bt.h"
#include "memoire.h"
#include "btlink_proto.h"
#include "chan.h"
#include "driver/gpio.h"
#include "driver/spi_slave.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "soc/gpio_struct.h"
#include "traces.h"

static const char *TAG = "link";

/* Câblages possibles côté Audio Kit (docs/cablage_essai_bluetooth.html). SCK, MOSI et CS sont
 * les broches natives des bus SPI de l'ESP32.
 *
 *   A : tout sur la barrette 2x7. MISO passe par IO22 et non par IO19, la broche native : IO19
 *       porte le condensateur de la touche KEY3 (8 µs de temps de montée mesurés), trop lent
 *       pour des données. Il convient à PRÊT, qui n'a qu'un front par échange.
 *   B : bus sur le connecteur P1, PRÊT sur IO22
 */
typedef struct {
    const char *name, *detail;
    spi_host_device_t host;
    int sck, mosi, miso, cs, ready;
} wiring_t;

static const wiring_t wirings[] = {
#ifndef CONFIG_BTLINK_BUS_B
    {"A", "barrette 2x7 : SCK IO18, MOSI IO23, MISO IO22, CS IO5, PRET IO19", SPI3_HOST, 18, 23, 22, 5, 19},
#endif
#ifndef CONFIG_BTLINK_BUS_A
    {"B", "connecteur P1 : SCK IO14, MOSI IO13, MISO IO12, CS IO15, PRET IO22", SPI2_HOST, 14, 13, 12, 15, 22},
#endif
};
#define N_WIRINGS (sizeof wirings / sizeof wirings[0])

/* La liaison est déclarée établie quand la radio acquitte nos paquets plusieurs fois de suite :
 * cela prouve que les deux sens passent. */
#define ACKS_TO_LOCK 3

static const wiring_t *volatile active;   /* liaison établie dans les deux sens */
static const wiring_t *volatile wiring;   /* câblage détecté */
static uint32_t ready_mask;
static uint8_t *tx, *rx;
static uint8_t tx_seq, rx_seq;
static bool test_mode;
static volatile uint32_t n_ok, n_bad, last_bad_bits;
static uint8_t bad_dump[24];
static volatile bool bad_dump_new;
static volatile uint32_t n_acked;
static volatile uint32_t n_empty;   /* échanges de 0 bit : CS vu sans horloge, voir handle_rx() */

/* Envoi d'un fichier à la radio (btlink_proto.h, BL_FLAG_FILE). `win` garde les octets
 * [base, base + len) du fichier, que la radio n'a pas encore confirmés. */
#define FT_WINDOW 4096
enum { FT_NONE, FT_GO, FT_OK, FT_ERR };
static struct {
    bool active;
    uint32_t size;
    uint32_t base, len;
    uint32_t want;                 /* position attendue par la radio, lue dans son dernier paquet */
    uint32_t sent, sent_n;         /* morceau émis au dernier échange */
    uint32_t undo_sent, undo_n;    /* valeurs d'avant, si l'échange s'avère vide */
    uint8_t win[FT_WINDOW];
} ft;
static portMUX_TYPE ft_mux = portMUX_INITIALIZER_UNLOCKED;
static SemaphoreHandle_t ft_sem;   /* de la place s'est libérée, ou la radio a répondu */
static volatile int ft_reply;
static char ft_err[BL_MSG_MAX];
static char probe_text[BL_MSG_MAX];

static QueueHandle_t ev_q, cmd_q;

/* ---------------------------------------------------------------- mesure des broches */

/* Temps que met une broche pilotée par l'ESP32 à changer d'état, en nanosecondes : une broche
 * libre bascule en moins de 100 ns, un condensateur de touche l'étire à plusieurs microsecondes.
 * Retourne -1 si elle ne bascule pas en 20 ms (tenue par l'extérieur). */
static int edge_ns(int pin, int level)
{
    const uint32_t mask = BIT(pin), limit = 240u * 1000u * 20u;
    portDISABLE_INTERRUPTS();
    uint32_t t0 = esp_cpu_get_cycle_count(), t = t0;
    if (level)
        GPIO.out_w1ts = mask;
    else
        GPIO.out_w1tc = mask;
    while (!!(GPIO.in & mask) != level && (t = esp_cpu_get_cycle_count()) - t0 < limit) {
    }
    t = esp_cpu_get_cycle_count();
    portENABLE_INTERRUPTS();
    return t - t0 >= limit ? -1 : (int)((uint64_t)(t - t0) * 1000u / 240u);
}

static void probe_pin(int pin, char *out, size_t size)
{
    gpio_config_t io = {.pin_bit_mask = BIT64(pin), .mode = GPIO_MODE_INPUT_OUTPUT};
    gpio_set_level(pin, 0);
    gpio_config(&io);
    vTaskDelay(pdMS_TO_TICKS(5));
    int rise = edge_ns(pin, 1);
    vTaskDelay(pdMS_TO_TICKS(5));
    int fall = edge_ns(pin, 0);
    gpio_set_direction(pin, GPIO_MODE_INPUT);
    ESP_LOGI(TAG, "broche IO%d : montée %d ns, descente %d ns%s", pin, rise, fall,
             rise < 0 || fall < 0 ? " (ne bascule pas : tenue par l'extérieur)"
             : rise > 500 || fall > 500 ? " -> chargée par un condensateur"
                                        : " -> libre");
    int worst = rise < 0 || fall < 0 ? -1 : rise > fall ? rise : fall;
    size_t n = strlen(out);
    if (worst < 0)
        snprintf(out + n, size - n, " %d:x", pin);
    else
        snprintf(out + n, size - n, " %d:%d.%d", pin, worst / 1000, worst % 1000 / 100);
}

/* Au démarrage : mesure des broches de la barrette 2x7 qui peuvent servir au bus.
 * IO19 et IO22 arrivent sur des entrées de la Discovery : on peut toujours les piloter.
 * IO18 et IO23 sont des sorties de la Discovery : on ne les pilote que si elle les a relâchées,
 * ce qu'elle signale en faisant battre CS (IO5) à 100 Hz (commande « bt probe » de sa console).
 * Une carte éteinte ou en fonctionnement normal ne produit pas ce battement. */
static void probe_pins(void)
{
#ifndef CONFIG_BTLINK_BUS_B
    snprintf(probe_text, sizeof probe_text, "PROBE us");
    probe_pin(19, probe_text, sizeof probe_text);
    probe_pin(22, probe_text, sizeof probe_text);
    gpio_config_t io = {.pin_bit_mask = BIT64(5), .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE};
    gpio_config(&io);
    int edges = 0, last = gpio_get_level(5);
    for (int i = 0; i < 60; i++) {
        vTaskDelay(pdMS_TO_TICKS(1));
        int v = gpio_get_level(5);
        edges += v != last;
        last = v;
    }
    if (edges >= 6) {
        probe_pin(18, probe_text, sizeof probe_text);
        probe_pin(23, probe_text, sizeof probe_text);
    } else {
        ESP_LOGI(TAG, "broches IO18 et IO23 : tenues par la Discovery, non mesurées (commande bt probe)");
    }
#endif
}

/* ---------------------------------------------------------------- échanges */

/* Le paquet est chargé dans le périphérique : un échange peut commencer (PRÊT bas) */
static void IRAM_ATTR on_setup(spi_slave_transaction_t *t)
{
    GPIO.out_w1tc = ready_mask;
}

/* Fin d'échange (CS remonté) : plus prêt, jusqu'au prochain paquet armé */
static void IRAM_ATTR on_done(spi_slave_transaction_t *t)
{
    GPIO.out_w1ts = ready_mask;
}

static void build_tx(void)
{
    bl_header_t *h = (bl_header_t *)tx;
    memset(tx, 0, BL_PACKET_SIZE);
    h->seq = ++tx_seq;
    h->ack = rx_seq;
    h->rx_bad = (uint16_t)n_bad;
    if (test_mode) {
        h->flags = BL_FLAG_TEST;
        h->frames = BL_PCM_MAX_FRAMES;
        bl_test_pattern(tx, h->seq);
    } else if (ft.active) {
        /* Fichier pour la radio. Si elle a pris le morceau précédent (elle l'attendait), on
         * enchaîne ; sinon on repart de la position qu'elle attend : ce qui s'est perdu repart
         * tout seul. Seul le dernier morceau peut ne pas être un multiple de 4 octets. */
        portENTER_CRITICAL(&ft_mux);
        ft.undo_sent = ft.sent;
        ft.undo_n = ft.sent_n;
        uint32_t next = ft.want == ft.sent ? ft.sent + ft.sent_n : ft.want, n = 0;
        if (next >= ft.base && next < ft.base + ft.len) {
            n = ft.base + ft.len - next;
            if (n > BL_PCM_BYTES)
                n = BL_PCM_BYTES;
            if (next + n < ft.size)
                n &= ~3u;
            memcpy(tx + BL_PCM_OFFSET, ft.win + (next - ft.base), n);
        }
        ft.sent = next;
        ft.sent_n = n;
        portEXIT_CRITICAL(&ft_mux);
        h->flags = BL_FLAG_FILE;
        h->frames = (uint8_t)((n + 3) / 4);
        bl_set_offset(h, next);
    } else if (active) {
        /* Données demandées par la radio (replay), ou son du téléphone : ce qui attend, 240 trames
         * au plus. Les deux ensemble (liste consultée pendant que le téléphone joue) : un paquet
         * sur deux. */
        static bool data_last;
        data_last = (!data_last || !audio_level(audio_phone)) && chan_fill(tx + BL_PCM_OFFSET);
        if (data_last)
            h->flags = BL_FLAG_DATA;
        else
            h->frames = (uint8_t)audio_read(audio_phone, tx + BL_PCM_OFFSET, BL_PCM_MAX_FRAMES);
        /* Rien d'autre dans ce paquet : il emporte des traces du modem, pour le journal du poste */
        if (!data_last && !h->frames && traces_fill(tx + BL_PCM_OFFSET, h->seq))
            h->flags |= BL_FLAG_LOG;
        h->rate = audio_rate_code();
        uint32_t left = audio_level(audio_phone);
        h->fill = (uint16_t)(left > 0xFFFF ? 0xFFFF : left);
        /* Enceinte reliée, en même temps : on dit à la radio combien de son on peut encore prendre */
        if (bt_speaker_streaming()) {
            h->flags |= BL_FLAG_SPK;
            h->space = (uint16_t)audio_room(audio_spk);
        }
    }
    if (active && xQueueReceive(ev_q, tx + BL_MSG_OFFSET, 0) == pdTRUE)
        h->msg_len = (uint8_t)strnlen((const char *)tx + BL_MSG_OFFSET, BL_MSG_MAX);
    bl_seal(tx);
}

/* Traite le paquet reçu. Retourne true si la radio y acquitte notre paquet précédent. */
static bool handle_rx(const spi_slave_transaction_t *t)
{
    /* (Un échange vide n'arrive pas jusqu'ici : la tâche renvoie le même paquet. L'ESP32 clôt un
     * échange dès que les 1 024 octets sont passés ; si la radio relâche CS plus tard que notre
     * réarmement, il voit CS bas puis haut sans horloge.) */
    if (t->trans_len != BL_PACKET_SIZE * 8 || !bl_check(rx)) {
        traces_lost();              /* le sort de notre paquet précédent ne sera pas connu */
        n_bad++;
        last_bad_bits = t->trans_len;
        if (!bad_dump_new) {
            memcpy(bad_dump, rx, sizeof bad_dump);
            bad_dump_new = true;
        }
        return false;
    }
    const bl_header_t *h = (const bl_header_t *)rx;
    n_ok++;
    rx_seq = h->seq;
    test_mode = (h->flags & BL_FLAG_TEST) != 0;
    if ((h->flags & BL_FLAG_SPK) && h->frames && bt_speaker_streaming())
        audio_write(audio_spk, rx + BL_PCM_OFFSET, (uint32_t)h->frames * 4u);   /* son pour l'enceinte */
    if (h->flags & BL_FLAG_DATA)
        chan_grant(bl_get_offset(h));
    if ((h->flags & BL_FLAG_LOG) && !h->frames && !(h->flags & (BL_FLAG_TEST | BL_FLAG_FILE)))
        traces_rx(rx + BL_PCM_OFFSET);          /* morceau du journal de la radio, pour la page */
    if ((h->flags & BL_FLAG_FILE) && ft.active) {
        /* La radio annonce où elle en est : ce qui précède n'a plus à être gardé */
        portENTER_CRITICAL(&ft_mux);
        ft.want = bl_get_offset(h);
        if (ft.want > ft.base && ft.want <= ft.base + ft.len) {
            uint32_t d = ft.want - ft.base;
            memmove(ft.win, ft.win + d, ft.len - d);
            ft.base += d;
            ft.len -= d;
        }
        portEXIT_CRITICAL(&ft_mux);
        xSemaphoreGive(ft_sem);
    }
    if (h->msg_len) {
        char m[BL_MSG_MAX + 1];
        memcpy(m, rx + BL_MSG_OFFSET, h->msg_len);
        m[h->msg_len] = 0;
        if (!strncmp(m, "FILE ", 5)) {
            /* (les commandes perdues ci-dessous sont tracées sans leur contenu s'il est secret) */
            /* Réponse de la radio à un envoi de fichier */
            if (!strcmp(m, "FILE GO")) {
                ft_reply = FT_GO;
            } else if (!strcmp(m, "FILE OK")) {
                ft_reply = FT_OK;
            } else {
                snprintf(ft_err, sizeof ft_err, "%s", m + 5);
                ft_reply = FT_ERR;
            }
            xSemaphoreGive(ft_sem);
        } else if (xQueueSend(cmd_q, m, 0) != pdTRUE)
            ESP_LOGW(TAG, "commande perdue (file pleine) : %.7s%s", m, strlen(m) > 7 ? "…" : "");
    }
    /* Ce paquet de la radio a été préparé après notre paquet précédent, numéro tx_seq - 1 */
    bool acked = h->ack == (uint8_t)(tx_seq - 1);
    /* Pour les traces, la preuve doit être sûre : une radio qui ne reçoit plus rien renvoie toujours
     * le même numéro, et les nôtres, sur 8 bits, repassent par lui tous les 256 échanges. Un paquet
     * arrivé fait avancer son acquittement. */
    static uint8_t last_ack;
    traces_fate((uint8_t)(tx_seq - 1), acked && h->ack != last_ack);
    last_ack = h->ack;
    if (!acked)
        return false;
    n_acked++;
    return true;
}

static esp_err_t wiring_open(const wiring_t *w)
{
    spi_bus_config_t bus = {
        .mosi_io_num = w->mosi,
        .miso_io_num = w->miso,
        .sclk_io_num = w->sck,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = BL_PACKET_SIZE,
        .isr_cpu_id = ESP_INTR_CPU_AFFINITY_1,
    };
    spi_slave_interface_config_t slv = {
        .spics_io_num = w->cs,
        .queue_size = 1,
        .mode = 1,   /* le DMA de l'esclave impose le mode 1 ou 3 */
        .post_setup_cb = on_setup,
        .post_trans_cb = on_done,
    };
    /* PRÊT : sortie, « pas prêt » (haut) tant qu'aucun paquet n'est armé */
    ready_mask = BIT(w->ready);
    gpio_set_level(w->ready, 1);
    gpio_config_t io = {.pin_bit_mask = BIT64(w->ready), .mode = GPIO_MODE_OUTPUT};
    gpio_config(&io);
    gpio_set_level(w->ready, 1);

    esp_err_t e = spi_slave_initialize(w->host, &bus, &slv, SPI_DMA_CH_AUTO);
    if (e != ESP_OK)
        return e;
    /* Lignes au repos si rien n'est branché : CS haut, horloge et données basses. MISO reste
     * sans tirage : sur le bus B c'est IO12, lue au démarrage. */
    gpio_set_pull_mode(w->cs, GPIO_PULLUP_ONLY);
    gpio_set_pull_mode(w->sck, GPIO_PULLDOWN_ONLY);
    gpio_set_pull_mode(w->mosi, GPIO_PULLDOWN_ONLY);
    /* MISO piloté deux fois moins fort que d'origine (10 mA au lieu de 20) : des fronts plus doux,
     * qui rayonnent moins dans la bande du DAB+ (voir bus_pins() de la radio). À 3 MHz il reste de
     * la marge : la radio lit la ligne une demi-période, 160 ns, après le front. */
    gpio_set_drive_capability(w->miso, GPIO_DRIVE_CAP_1);
    return ESP_OK;
}

/* Quel câblage est branché ? On se déclare prêt sur les broches PRÊT des deux câblages, et on
 * regarde sur quelle broche CS la radio lance un échange. Aucun bus SPI n'est encore armé : cet
 * échange est perdu, la radio le compte comme une tentative. */
static const wiring_t *detect_wiring(void)
{
    if (N_WIRINGS == 1)
        return &wirings[0];
    for (unsigned i = 0; i < N_WIRINGS; i++) {
        gpio_config_t cs = {.pin_bit_mask = BIT64(wirings[i].cs), .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE};
        gpio_config(&cs);
        gpio_config_t rdy = {.pin_bit_mask = BIT64(wirings[i].ready), .mode = GPIO_MODE_OUTPUT};
        gpio_config(&rdy);
        gpio_set_level(wirings[i].ready, 0);
    }
    const wiring_t *found = NULL;
    for (unsigned n = 0; !found; n++) {
        for (unsigned i = 0; i < N_WIRINGS && !found; i++) {
            if (gpio_get_level(wirings[i].cs))
                continue;
            esp_rom_delay_us(200);   /* un vrai échange tient CS bas plus longtemps qu'un parasite */
            if (!gpio_get_level(wirings[i].cs))
                found = &wirings[i];
        }
        if (n % 5000 == 4999)
            ESP_LOGI(TAG, "en attente d'un échange de la radio (CS sur IO5 ou sur IO15)");
        vTaskDelay(1);
    }
    for (unsigned i = 0; i < N_WIRINGS; i++) {
        gpio_set_level(wirings[i].ready, 1);
        gpio_set_direction(wirings[i].ready, GPIO_MODE_INPUT);
    }
    while (!gpio_get_level(found->cs))
        vTaskDelay(1);
    vTaskDelay(pdMS_TO_TICKS(5));
    return found;
}

static void link_task(void *arg)
{
    probe_pins();
    const wiring_t *w = detect_wiring();
    ESP_LOGI(TAG, "câblage %s (%s)", w->name, w->detail);
    esp_err_t e = wiring_open(w);
    if (e != ESP_OK) {
        /* Sans liaison le modem ne sert à rien, et ne peut même plus être mis à jour : on repart */
        ESP_LOGE(TAG, "initialisation du bus impossible (%s) : redémarrage", esp_err_to_name(e));
        vTaskDelay(pdMS_TO_TICKS(3000));
        esp_restart();
    }
    wiring = w;
    unsigned acks = 0;
    bool rebuild = true;
    for (;;) {
        /* Après un échange vide, le même paquet repart tel quel : rien de ce qu'il porte (événement,
         * son, morceau de fichier) n'a été émis, rien ne doit en être perdu */
        if (rebuild)
            build_tx();
        spi_slave_transaction_t t = {
            .length = BL_PACKET_SIZE * 8,
            .tx_buffer = tx,
            .rx_buffer = rx,
        };
        if (spi_slave_transmit(w->host, &t, portMAX_DELAY) != ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        rebuild = t.trans_len != 0;
        if (!rebuild) {
            n_empty++;
            continue;
        }
        acks = handle_rx(&t) ? acks + 1 : 0;
        if (!active && acks >= ACKS_TO_LOCK) {
            active = w;
            ESP_LOGI(TAG, "liaison établie avec la radio, dans les deux sens");
            if (probe_text[0])
                link_event("%s", probe_text);
        }
    }
}

/* Trace périodique : sert au diagnostic quand rien ne passe */
static void stats_task(void *arg)
{
    uint32_t ok = 0, bad = 0, acked = 0, snd = 0, empty = 0, drops = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(5000));
        bt_stats_log();
        memoire_poll();
        audio_stats_t a;
        audio_stats(audio_phone, &a);
        if (a.in_frames != snd) {
            TRACE_SERIE(TAG, "son du téléphone : %lu Hz, %lu trames en 5 s, en attente %lu, jetées %lu%s",
                     (unsigned long)audio_rate(), (unsigned long)(a.in_frames - snd), (unsigned long)a.level,
                     (unsigned long)a.dropped, active ? "" : " (la radio ne les prend pas : liaison non établie)");
            snd = a.in_frames;
        }
        if (a.dropped != drops && active) {
            link_event("AUDIO DROP %lu", (unsigned long)(a.dropped - drops));   /* son perdu chez le modem */
            drops = a.dropped;
        }
        if (bad_dump_new) {
            char hex[sizeof bad_dump * 3 + 1];
            for (unsigned i = 0; i < sizeof bad_dump; i++)
                sprintf(hex + 3 * i, "%02x ", bad_dump[i]);
            ESP_LOGW(TAG, "paquet refusé (%lu bits), début : %s", (unsigned long)last_bad_bits, hex);
            bad_dump_new = false;
        }
        if (n_ok == ok && n_bad == bad)
            continue;
        /* Dans le journal : seulement quand des paquets sont refusés, et le reste du temps rien */
        if (n_bad != bad && active)
            ESP_LOGW(TAG, "%lu paquets de la radio refusés en 5 s (%lu depuis le démarrage)", (unsigned long)(n_bad - bad),
                     (unsigned long)n_bad);
        TRACE_SERIE(TAG, "câblage %s : %lu paquets reçus corrects (+%lu), %lu refusés (+%lu), %lu des nôtres acquittés (+%lu)%s",
                 wiring ? wiring->name : "?", (unsigned long)n_ok, (unsigned long)(n_ok - ok), (unsigned long)n_bad,
                 (unsigned long)(n_bad - bad), (unsigned long)n_acked, (unsigned long)(n_acked - acked),
                 n_ok != ok && n_acked == acked ? " -> la radio ne reçoit pas nos paquets : voir MISO et PRÊT" : "");
        if (n_empty != empty) {
            TRACE_SERIE(TAG, "échanges vides (CS relâché tard par la radio) : %lu (+%lu)", (unsigned long)n_empty,
                     (unsigned long)(n_empty - empty));
            empty = n_empty;
        }
        ok = n_ok;
        bad = n_bad;
        acked = n_acked;
    }
}

void link_init(void)
{
    ev_q = xQueueCreate(16, BL_MSG_MAX);
    cmd_q = xQueueCreate(8, BL_MSG_MAX + 1);
    ft_sem = xSemaphoreCreateBinary();
    tx = heap_caps_calloc(1, BL_PACKET_SIZE, MALLOC_CAP_DMA);
    rx = heap_caps_calloc(1, BL_PACKET_SIZE, MALLOC_CAP_DMA);
    assert(ev_q && cmd_q && tx && rx);

    for (unsigned i = 0; i < N_WIRINGS; i++)
        ESP_LOGI(TAG, "câblage possible %s : %s", wirings[i].name, wirings[i].detail);
    xTaskCreatePinnedToCore(link_task, "link", 4096, NULL, 21, NULL, 1);
    xTaskCreatePinnedToCore(stats_task, "link_stats", 3072, NULL, 2, NULL, 1);
}

bool link_is_up(void)
{
    return active != NULL;
}

/* ---------------------------------------------------------------- envoi d'un fichier */

/* Attend une réponse de la radio (FILE GO, FILE OK ou FILE ERR) */
static esp_err_t ft_wait_reply(int expected, uint32_t ms)
{
    TickType_t t0 = xTaskGetTickCount();
    while (ft_reply == FT_NONE) {
        TickType_t el = xTaskGetTickCount() - t0;
        if (el >= pdMS_TO_TICKS(ms))
            return ESP_ERR_TIMEOUT;
        xSemaphoreTake(ft_sem, pdMS_TO_TICKS(ms) - el);
    }
    return ft_reply == expected ? ESP_OK : ESP_FAIL;
}

static esp_err_t file_begin(const char *verb, uint32_t size);

esp_err_t link_file_begin(uint32_t size)
{
    return file_begin("BEGIN", size);
}

esp_err_t link_file_begin_sound(uint32_t size)
{
    return file_begin("SON", size);
}

static esp_err_t file_begin(const char *verb, uint32_t size)
{
    if (!active)
        return ESP_ERR_INVALID_STATE;
    portENTER_CRITICAL(&ft_mux);
    ft.active = false;
    ft.size = size;
    ft.base = ft.len = ft.want = ft.sent = ft.sent_n = 0;
    portEXIT_CRITICAL(&ft_mux);
    ft_err[0] = 0;
    ft_reply = FT_NONE;
    link_event("FILE %s %lu", verb, (unsigned long)size);
    /* La radio efface sa zone d'attente : plusieurs secondes */
    esp_err_t e = ft_wait_reply(FT_GO, 60000);
    ft.active = e == ESP_OK;
    return e;
}

esp_err_t link_file_write(const uint8_t *data, size_t len)
{
    TickType_t progress = xTaskGetTickCount();
    while (len) {
        if (ft_reply == FT_ERR)
            return ESP_FAIL;
        portENTER_CRITICAL(&ft_mux);
        size_t n = FT_WINDOW - ft.len;
        if (n > len)
            n = len;
        memcpy(ft.win + ft.len, data, n);
        ft.len += n;
        portEXIT_CRITICAL(&ft_mux);
        data += n;
        len -= n;
        if (n) {
            progress = xTaskGetTickCount();
        } else {
            if (xTaskGetTickCount() - progress > pdMS_TO_TICKS(15000))
                return ESP_ERR_TIMEOUT;
            xSemaphoreTake(ft_sem, pdMS_TO_TICKS(200));
        }
    }
    return ESP_OK;
}

esp_err_t link_file_end(uint32_t crc)
{
    /* Attendre que la radio ait tout pris */
    uint32_t last = ft.base;
    TickType_t progress = xTaskGetTickCount();
    while (ft.base < ft.size) {
        if (ft_reply == FT_ERR)
            return ESP_FAIL;
        if (ft.base != last) {
            last = ft.base;
            progress = xTaskGetTickCount();
        } else if (xTaskGetTickCount() - progress > pdMS_TO_TICKS(15000)) {
            return ESP_ERR_TIMEOUT;
        }
        xSemaphoreTake(ft_sem, pdMS_TO_TICKS(200));
    }
    ft.active = false;
    ft_reply = FT_NONE;
    link_event("FILE END %08lx", (unsigned long)crc);
    /* La radio relit toute l'image avant de répondre */
    return ft_wait_reply(FT_OK, 60000);
}

void link_file_abort(void)
{
    ft.active = false;
    link_event("FILE ABORT");
}

const char *link_file_error(void)
{
    return ft_err;
}

uint32_t link_file_done(void)
{
    return ft.base;
}

void link_hello(void)
{
    /* La demande peut arriver juste avant que le câblage soit retenu */
    for (int i = 0; i < 50 && !active; i++)
        vTaskDelay(pdMS_TO_TICKS(10));
    link_event("HELLO bt_modem %s cablage %s", esp_app_get_description()->version, wiring ? wiring->name : "?");
}

void link_event(const char *fmt, ...)
{
    char m[BL_MSG_MAX] = {0};
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(m, sizeof m, fmt, ap);
    va_end(ap);
    if (xQueueSend(ev_q, m, 0) != pdTRUE)
        ESP_LOGW(TAG, "événement perdu (file pleine) : %s", m);
}

bool link_event_room(unsigned n)
{
    return ev_q && uxQueueSpacesAvailable(ev_q) >= n;
}

void link_wait_command(char *buf)
{
    xQueueReceive(cmd_q, buf, portMAX_DELAY);
}
