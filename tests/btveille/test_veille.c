/* Veille du modem (btlink_suspend, btlink_resume) : le vrai btlink.c, un modem simulé.
 *
 * Deux tâches comme sur la carte, la liaison (priorité 4) et la tâche principale (priorité 3),
 * ordonnancées une à la fois dans un temps simulé. Le modem met BOOT_MS à démarrer, perd tout quand
 * RST passe à la masse, et coupe son Bluetooth en `off_ms` (ou jamais). */
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define section(nom) unused   /* zone DMA de la carte : sans objet ici */
#include "../../firmware/App/bt/btlink.c"

#define BOOT_MS 1500u

/* ---------------------------------------------------------------- ordonnanceur */

enum { LINK = 0, MAIN = 1 };
static struct { TickType_t wake; bool forever, on_notify, ready; uint32_t notif; } tk[2];
static int cur = MAIN;
static TickType_t now_ms;
static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;

TickType_t xTaskGetTickCount(void) { return now_ms; }

static bool runnable(int t)
{
    return tk[t].ready || (tk[t].on_notify && tk[t].notif) || (!tk[t].forever && (int32_t)(now_ms - tk[t].wake) >= 0);
}

/* Donne la main à la tâche prête la plus prioritaire ; avance le temps s'il n'y en a pas */
static void schedule(int me)
{
    int next;
    for (;;) {
        if (runnable(LINK)) { next = LINK; break; }
        if (runnable(MAIN)) { next = MAIN; break; }
        now_ms++;
    }
    tk[next].ready = true;
    tk[next].on_notify = false;
    cur = next;
    pthread_cond_broadcast(&cv);
    while (cur != me)
        pthread_cond_wait(&cv, &mx);
}

static int self(void) { return cur; }

static void block(TickType_t n, bool on_notify)
{
    int me = self();
    tk[me].ready = false;
    tk[me].on_notify = on_notify;
    tk[me].forever = n == portMAX_DELAY;
    tk[me].wake = now_ms + n;
    schedule(me);
}

void vTaskDelay(TickType_t n) { block(n, false); }

uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t wait)
{
    int me = self();
    if (!tk[me].notif && wait)
        block(wait, true);
    uint32_t n = tk[me].notif;
    tk[me].notif = 0;
    return n;
}

void xTaskNotifyGive(TaskHandle_t t)
{
    tk[t].notif++;
    if (self() == MAIN && t == LINK && tk[LINK].on_notify)
        schedule(MAIN);      /* la liaison, plus prioritaire, passe devant */
}

void vTaskNotifyGiveFromISR(TaskHandle_t t, BaseType_t *woken) { tk[t].notif++; *woken = pdTRUE; }

static void (*link_fn)(void *);
static void *link_thread(void *a)
{
    pthread_mutex_lock(&mx);
    while (cur != LINK)
        pthread_cond_wait(&cv, &mx);
    link_fn(a);
    return NULL;
}

BaseType_t xTaskCreate(void (*fn)(void *), const char *name, int stack, void *arg, int prio, TaskHandle_t *out)
{
    pthread_t th;
    link_fn = fn;
    *out = LINK;
    tk[LINK].ready = true;
    pthread_create(&th, NULL, link_thread, arg);
    return pdTRUE;
}

/* ---------------------------------------------------------------- files */

struct queue { int n, size, count; uint8_t data[16][BL_MSG_MAX]; };
QueueHandle_t xQueueCreate(int n, int size)
{
    QueueHandle_t q = calloc(1, sizeof *q);
    q->n = n;
    q->size = size;
    return q;
}
BaseType_t xQueueSend(QueueHandle_t q, const void *item, TickType_t wait)
{
    if (q->count == q->n)
        return pdFALSE;
    memcpy(q->data[q->count++], item, (size_t)q->size);
    return pdTRUE;
}
BaseType_t xQueueReceive(QueueHandle_t q, void *item, TickType_t wait)
{
    if (!q->count)
        return pdFALSE;
    memcpy(item, q->data[0], (size_t)q->size);
    memmove(q->data[0], q->data[1], sizeof q->data[0] * 15);
    q->count--;
    return pdTRUE;
}
int uxQueueMessagesWaiting(QueueHandle_t q) { return q->count; }
void xQueueReset(QueueHandle_t q) { q->count = 0; }

/* ---------------------------------------------------------------- modem simulé */

GPIO_TypeDef gpio_f, gpio_j, gpio_k;
TIM_TypeDef tim1, tim13;
DWT_TypeDef dwt;
CoreDebug_TypeDef core_debug;
SPI_TypeDef spi5;
uint32_t SystemCoreClock = 400000000u;

static struct {
    bool held, bt;
    TickType_t since;          /* dernier changement de RST */
    TickType_t off_at;         /* fin de la coupure du Bluetooth, 0 = pas demandée */
    uint32_t off_ms;           /* sa durée ; 0 = ne répond jamais */
    uint8_t seq, last_rx;
    char ev[8][BL_MSG_MAX + 1];
    int n_ev;
    uint32_t exchanges, boots, min_hold, bt_off_cmds, hard_cuts;
    char got[64][BL_MSG_MAX + 1];
    int n_got;
    /* Enceinte reliée : le modem garde le son de la radio dans un anneau de BL_SPK_RING_FRAMES trames
     * et le joue à 44,1 kHz */
    bool spk;
    uint32_t spk_x1000;        /* trames en attente, en millièmes */
    TickType_t spk_at;         /* dernier relevé */
    uint32_t spk_min, spk_max, spk_frames, spk_dry;
    uint16_t spk_space_told;   /* place libre telle qu'elle sera annoncée au prochain échange */
    bool phone;                /* un téléphone joue : le modem annonce du son en attente */
} md = {.bt = true};

/* Le modem a joué depuis le dernier relevé */
static void md_spk_run(void)
{
    uint32_t used = (now_ms - md.spk_at) * 44100u;
    md.spk_at = now_ms;
    if (used > md.spk_x1000) {
        md.spk_dry += used - md.spk_x1000;      /* anneau vide : silence dans l'enceinte */
        md.spk_x1000 = 0;
    } else {
        md.spk_x1000 -= used;
    }
    if (md.spk_x1000 / 1000u < md.spk_min)
        md.spk_min = md.spk_x1000 / 1000u;
}

static bool md_alive(void) { return !md.held && now_ms - md.since >= BOOT_MS; }
static void md_event(const char *m) { if (md.n_ev < 8) snprintf(md.ev[md.n_ev++], sizeof md.ev[0], "%s", m); }

void HAL_GPIO_WritePin(GPIO_TypeDef *g, uint32_t pin, GPIO_PinState s)
{
    if (g != GPIOJ || pin != GPIO_PIN_0 || md.held == (s == GPIO_PIN_RESET))
        return;
    if (s == GPIO_PIN_RESET) {
        md.hard_cuts += md_alive() && md.bt;   /* coupé Bluetooth allumé */
    } else {
        if (now_ms - md.since < md.min_hold)
            md.min_hold = now_ms - md.since;
        md.boots++;
        md.bt = true;
        md.off_at = 0;
        md.n_ev = 0;
    }
    md.held = s == GPIO_PIN_RESET;
    md.since = now_ms;
}

/* PRÊT (actif bas) sur D12, comme sur le montage d'essai */
GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *g, uint32_t pin)
{
    return g == GPIOJ && pin == GPIO_PIN_11 && md_alive() ? GPIO_PIN_RESET : GPIO_PIN_SET;
}

void TIM8_UP_TIM13_IRQHandler(void);
void TIM1_CC_IRQHandler(void);

HAL_StatusTypeDef HAL_SPI_TransmitReceive_DMA(SPI_HandleTypeDef *h, const uint8_t *tx, uint8_t *rx, uint16_t n)
{
    static uint8_t in[BL_PACKET_SIZE];
    md.exchanges++;
    memcpy(in, tx, n);
    memset(rx, 0, n);
    if (md.spk)
        vTaskDelay(3);         /* sur le poste un échange prend 2,6 ms à 3125 kHz, plus l'attente de PRÊT */
    if (md_alive() && bl_check(in)) {
        const bl_header_t *c = (const bl_header_t *)in;
        bl_header_t *r = (bl_header_t *)rx;
        if (md.off_at && (int32_t)(now_ms - md.off_at) >= 0) {
            md.off_at = 0;
            md.bt = false;
            md_event("SINK OFF");
            md_event("BT OFF");
        }
        r->seq = ++md.seq;
        r->ack = md.last_rx;      /* le paquet en cours n'est pas encore lu quand la réponse part */
        md.last_rx = c->seq;
        if (md.phone)
            r->fill = 600;
        if (md.spk) {
            /* La place annoncée n'est ni celle de maintenant ni celle d'après ce paquet : le vrai
             * modem prépare sa réponse dès la fin de l'échange précédent (link.c, build_tx), puis
             * attend. Elle date donc de là. */
            r->flags |= BL_FLAG_SPK;
            r->space = md.spk_space_told;
            md_spk_run();
            if (c->flags & BL_FLAG_SPK) {
                md.spk_x1000 += c->frames * 1000u;
                md.spk_frames += c->frames;
                if (md.spk_x1000 / 1000u > md.spk_max)
                    md.spk_max = md.spk_x1000 / 1000u;
            }
            md.spk_space_told = (uint16_t)(BL_SPK_RING_FRAMES - md.spk_x1000 / 1000u);
        }
        if (md.n_ev) {
            r->msg_len = (uint8_t)strlen(md.ev[0]);
            memcpy(rx + BL_MSG_OFFSET, md.ev[0], r->msg_len);
            memmove(md.ev[0], md.ev[1], sizeof md.ev[0] * 7);
            md.n_ev--;
        }
        bl_seal(rx);
        if (c->msg_len) {
            char *m = md.got[md.n_got++ % 64];
            snprintf(m, BL_MSG_MAX + 1, "%.*s", c->msg_len, (const char *)in + BL_MSG_OFFSET);
            if (!strcmp(m, "HELLO"))
                md_event("HELLO bt_modem essai");
            if (!strcmp(m, "BT OFF")) {
                md.bt_off_cmds++;
                if (md.off_ms)
                    md.off_at = now_ms + md.off_ms;
            }
        }
    }
    HAL_SPI_TxRxCpltCallback(h);
    /* Le modem se réarme aussitôt et le dit par un front de PRÊT, que la radio capte par un
     * temporisateur : sans ce front elle attendrait 5 ms avant de regarder le niveau de la ligne */
    if (md.spk && md_alive()) {
        if (tim13.DIER & TIM_DIER_CC1IE) {
            tim13.SR |= TIM_SR_CC1IF;
            TIM8_UP_TIM13_IRQHandler();
        }
        if (tim1.DIER & TIM_DIER_CC2IE) {
            tim1.SR |= TIM_SR_CC2IF;
            TIM1_CC_IRQHandler();
        }
    }
    return HAL_OK;
}

/* ---------------------------------------------------------------- le reste de la radio */

static char upd_key[12];
static bool ctl_up, rp_up;
const char *fwupdate_key(void) { return upd_key; }
bool fwupdate_active(void) { return false; }
void fwupdate_link_up(void) {}
bool fwupdate_message(const char *m) { return false; }
uint32_t fwupdate_offset(void) { return 0; }
void fwupdate_data(uint32_t o, const uint8_t *d, uint32_t n) {}
bool fwupdate_hold(void) { return upd_key[0]; }
void fwupdate_poll(bool up) {}
/* sons de l'utilisateur (audio/sons.c) : aucun n'arrive pendant ces essais */
bool sons_message(const char *m) { return false; }
bool sons_rx_active(void) { return false; }
uint32_t sons_rx_offset(void) { return 0; }
void sons_rx_data(uint32_t o, const uint8_t *d, uint32_t n) {}
void sons_poll(void) {}
/* journal par la liaison (bt/jrnlink.c) : la page ne le lit pas pendant ces essais */
bool jrnlink_message(const char *m) { return false; }
bool telctl_event(const char *m) { return false; }
void jrnlink_link(bool up) {}
void jrnlink_poll(void) {}
void jrnlink_rx(const uint8_t *zone) {}
bool jrnlink_active(void) { return false; }
bool jrnlink_fill(uint8_t *zone, uint8_t seq) { return false; }
void jrnlink_fate(uint8_t seq, bool arrived) {}
void jrnlink_lost(void) {}
void btctl_event(const char *m) {}
void btctl_link(bool up) { ctl_up = up; }
static bool spk_on;
bool btctl_speaker_on(void) { return spk_on; }
void btctl_tick(void) {}
void btctl_get(btctl_status_t *s) { memset(s, 0, sizeof *s); }
void btspk_stats(btspk_stats_t *s) { memset(s, 0, sizeof *s); }
/* La radio a d'ordinaire 100 ms de son d'avance pour l'enceinte : elle donne ce qu'on lui demande.
 * `spk_dry` : elle n'en a plus (c'est le cas après le départ, l'avance étant passée chez le modem) et
 * ne peut donner que ce qu'elle vient de jouer, qui lui arrive par blocs de 10 ms, soit 441 trames. */
static bool spk_dry;
static uint32_t spk_have;
static TickType_t spk_block_at;
/* Avant chaque demande de son, la liaison dit à la conversion ce qui manque au modem : c'est ce qui
 * lui fait mettre de côté, au départ, l'avance que le modem prend d'un coup (btspk.h) */
static uint32_t spk_need_told, spk_need_max, spk_need_calls, spk_produce_calls, spk_unannounced;
static bool spk_need_fresh;
void btspk_peer_need(uint32_t frames)
{
    spk_need_told = frames;
    spk_need_fresh = true;
    spk_need_calls++;
    if (frames > spk_need_max)
        spk_need_max = frames;
}
uint32_t btspk_produce(int16_t *d, uint32_t m)
{
    spk_produce_calls++;
    if (!spk_need_fresh || m > spk_need_told)
        spk_unannounced++;
    spk_need_fresh = false;
    if (spk_dry) {
        while ((int32_t)(now_ms - spk_block_at) >= 10) {
            spk_block_at += 10;
            spk_have += 441;
        }
        if (m > spk_have)
            m = spk_have;
        spk_have -= m;
    }
    memset(d, 0, m * 4u);
    return m;
}
void btaudio_feed(const int16_t *p, uint32_t f, uint32_t r) {}
void btaudio_peer_fill(uint32_t f) {}
void btaudio_stats(btaudio_stats_t *s) { memset(s, 0, sizeof *s); }
bool replay_link_event(const char *m) { return false; }
void replay_link_up(bool up) { rp_up = up; }
void replay_link_poll(void) {}
/* Wi-Fi : essayé à part (tests/wifi) */
void wifictl_event(const char *m) { (void)m; }
void wifictl_link(bool up) { (void)up; }
void wifictl_poll(void) {}
void bugctl_event(const char *m) { (void)m; }
void bugctl_link(bool up) { (void)up; }
void bugctl_poll(void) {}
void majauto_event(const char *m) { (void)m; }
void majauto_link(bool up) { (void)up; }
bool replay_link_grant(uint32_t *g) { return false; }
bool replay_link_receive(const uint8_t *p) { return false; }

/* ---------------------------------------------------------------- essais */

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); } } while (0)

/* Attend la liaison ; retourne le temps mis */
static uint32_t wait_up(uint32_t max)
{
    TickType_t t0 = now_ms;
    while (!ctl_up && now_ms - t0 < max)
        vTaskDelay(10);
    return now_ms - t0;
}

/* Comme power_poll() : redemande à chaque tour jusqu'à ce que le modem dorme */
static uint32_t suspend_wait(uint32_t max)
{
    TickType_t t0 = now_ms;
    while (!btlink_suspend() && now_ms - t0 < max)
        vTaskDelay(10);
    return now_ms - t0;
}

int main(int argc, char **argv)
{
    /* Heure de départ : la radio compte les millisecondes sur 32 bits, et reste en marche des mois.
     * Le même essai repasse à un moment où ce compteur a dépassé 2^31 : une échéance jamais remise
     * à jour redevenait alors « à venir », et la liaison travaillait sans pause. */
    if (argc > 1)
        now_ms = (TickType_t)strtoul(argv[1], NULL, 0);
    printf("heure de départ : %u ms\n", (unsigned)now_ms);
    pthread_mutex_lock(&mx);
    tk[MAIN].ready = true;
    md.min_hold = 0xFFFFFFFFu;
    md.off_ms = 400;
    btlink_init();
    btlink_resume();           /* power_poll() l'appelle en permanence, radio éveillée */

    printf("1. démarrage, puis veille normale\n");
    uint32_t up = wait_up(10000);
    CHECK(ctl_up && rp_up);
    vTaskDelay(1000);
    CHECK(!md.held);
    uint32_t t = suspend_wait(5000);
    printf("   liaison en %u ms, modem éteint en %u ms\n", up, t);
    CHECK(md.held && !ctl_up && !rp_up);
    CHECK(md.bt_off_cmds == 1 && md.hard_cuts == 0 && t < BT_OFF_MS);

    printf("2. une nuit : le RTC réveille la radio toutes les 15 s, le modem ne bouge pas\n");
    uint32_t ex = md.exchanges, boots = md.boots;
    for (int i = 0; i < 8 * 240; i++) {
        vTaskDelay(120);       /* Stop : le temps de la radio s'arrête ; seuls comptent les instants d'éveil */
        CHECK(btlink_suspend());
    }
    CHECK(md.held && md.exchanges == ex && md.boots == boots);

    printf("3. réveil : le modem redémarre et la liaison revient\n");
    btlink_send("VIEUX");      /* arrivé trop tard pour le modem d'avant, gardé pour le suivant */
    md.n_got = 0;
    btlink_resume();
    CHECK(!md.held && md.boots == boots + 1);
    up = wait_up(10000);
    vTaskDelay(500);
    CHECK(ctl_up && rp_up);
    int hello = 0;
    for (int i = 0; i < md.n_got; i++)
        hello += !strcmp(md.got[i], "HELLO");
    CHECK(hello == 1);
    printf("   liaison rétablie en %u ms, dont %u de démarrage du modem\n", up, BOOT_MS);

    printf("4. un toucher annule la veille pendant la coupure du Bluetooth\n");
    md.off_ms = 800;
    md.min_hold = 0xFFFFFFFFu;
    boots = md.boots;
    CHECK(!btlink_suspend());
    vTaskDelay(100);
    CHECK(!btlink_suspend());
    btlink_resume();
    vTaskDelay(100);
    CHECK(!md.held && md.boots == boots + 1 && md.min_hold >= 20);   /* redémarré, pas laissé sans Bluetooth */
    wait_up(10000);
    CHECK(ctl_up);

    printf("5. le modem ne confirme pas\n");
    vTaskDelay(500);
    md.off_ms = 0;
    t = suspend_wait(5000);
    printf("   éteint quand même en %u ms\n", t);
    CHECK(md.held && t >= BT_OFF_MS && t < BT_OFF_MS + 100);

    printf("6. veille redemandée pendant que le modem démarre\n");
    btlink_resume();
    vTaskDelay(300);
    uint32_t cmds = md.bt_off_cmds;
    t = suspend_wait(5000);
    CHECK(md.held && t <= 50 && md.bt_off_cmds == cmds);
    btlink_resume();

    printf("7. mode mise à jour : le modem reste allumé\n");
    wait_up(10000);
    CHECK(ctl_up);
    snprintf(upd_key, sizeof upd_key, "12345678");
    boots = md.boots;
    CHECK(btlink_suspend());
    vTaskDelay(5000);
    CHECK(btlink_suspend() && !md.held && md.boots == boots && ctl_up);

    printf("8. enceinte Bluetooth : la liaison ne travaille que pour porter du son\n");
    upd_key[0] = 0;
    md.spk = spk_on = true;
    md.spk_x1000 = 0;
    md.spk_space_told = BL_SPK_RING_FRAMES;
    md.spk_at = now_ms;
    spk_need_max = spk_need_calls = spk_produce_calls = spk_unannounced = 0;
    vTaskDelay(2000);          /* le temps de remplir l'avance du modem */
    /* la conversion a su que le modem partait à vide, et l'a su avant chaque demande */
    CHECK(spk_need_max >= 4000 && spk_produce_calls > 100 && spk_need_calls == spk_produce_calls && spk_unannounced == 0);
    for (int pass = 0; pass < 2; pass++) {
        /* seconde passe : la radio n'a plus d'avance, le son lui arrive par blocs de 10 ms */
        spk_dry = pass;
        spk_have = 0;
        spk_block_at = now_ms;
        vTaskDelay(1000);
        md_spk_run();
        md.spk_min = 0xFFFFFFFFu;
        md.spk_max = md.spk_dry = md.spk_frames = 0;
        ex = md.exchanges;
        vTaskDelay(20000);
        md_spk_run();
        uint32_t per_s = (md.exchanges - ex) / 20, busy = (md.exchanges - ex) * 3u / 200u;
        printf("   %s : %u échanges par seconde, bus occupé %u %% du temps, avance du modem de %u à %u trames\n",
               pass ? "radio sans avance" : "radio en avance", per_s, busy, md.spk_min, md.spk_max);
        /* le son arrive : 44 100 trames par seconde, jamais de silence, jamais de trop-plein */
        /* (radio en avance : à 240 trames de la cible, pas davantage. Daté de l'instant où il est
         * lu au lieu de celui où le modem l'a fait, le relevé donnait 350 trames de moins.) */
        CHECK(md.spk_dry == 0 && md.spk_min >= (pass ? 2048u : 3600u) && md.spk_max <= BL_SPK_RING_FRAMES);
        CHECK(md.spk_frames >= 20 * 44100u - 500 && md.spk_frames <= 20 * 44100u + 500);
        /* sans un échange de trop : 184 paquets pleins par seconde suffisent, la boucle sans pause en
         * faisait 333 (le bus occupé tout le temps) */
        CHECK(per_s >= 180 && per_s <= (pass ? 230u : 190u));
    }
    /* un téléphone joue en même temps : rien ne change pour lui, les échanges s'enchaînent ; il se
     * tait : une demi-seconde plus tard la liaison ne travaille de nouveau que pour l'enceinte */
    spk_dry = false;
    md.phone = true;
    vTaskDelay(1000);
    ex = md.exchanges;
    vTaskDelay(5000);
    CHECK((md.exchanges - ex) / 5 >= 300);
    md.phone = false;
    vTaskDelay(1000);
    ex = md.exchanges;
    vTaskDelay(5000);
    CHECK((md.exchanges - ex) / 5 >= 180 && (md.exchanges - ex) / 5 <= 190);
    /* une commande n'attend pas la fin d'une pause : elle part au plus tard à l'échange qui suit
     * celui en cours, soit 6 ms, comme avant */
    md.n_got = 0;
    btlink_send("ESSAI");
    vTaskDelay(7);
    CHECK(md.n_got == 1 && !strcmp(md.got[0], "ESSAI"));
    md.spk = spk_on = spk_dry = false;
    vTaskDelay(1000);
    /* enceinte arrêtée : retour à la cadence de repos, un échange par 100 ms */
    ex = md.exchanges;
    vTaskDelay(5000);
    CHECK(md.exchanges - ex >= 45 && md.exchanges - ex <= 60);

    printf(fails ? "%d échec(s)\n" : "tout est bon\n", fails);
    return fails != 0;
}
