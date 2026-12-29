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
#ifndef BTLINK_C              /* « make avant » : la liaison de la radio 0.19.2, pour comparer (scénario 9) */
#define BTLINK_C "../../firmware/App/bt/btlink.c"
#endif
/* « test_son » (-DVRAI_BTSPK) : la vraie conversion du son de l'enceinte (btspk.c) derrière la vraie liaison,
 * à la place des bouchons ; la liaison l'appelle à travers le banc, qui compte son temps de calcul. Aucun
 * autre banc ne joint ces deux fichiers, et c'est entre eux que la relecture du 28/12/2026 a trouvé deux
 * défauts de la première écriture (son préparé puis jeté, retard faussé après une suspension). */
#ifdef VRAI_BTSPK
#define btspk_produce son_produce
#endif
#include BTLINK_C
#ifdef VRAI_BTSPK
#undef btspk_produce
uint32_t btspk_produce(int16_t *dst, uint32_t max);
#endif

#define BOOT_MS 1500u

/* ---------------------------------------------------------------- ordonnanceur */

enum { LINK = 0, MAIN = 1 };
static struct { TickType_t wake; bool forever, on_notify, ready; uint32_t notif; } tk[2];
static int cur = MAIN;
#ifdef VRAI_BTSPK
TickType_t test_ticks;         /* l'heure de btspk.c (tests/btspk/stubs) : la même */
#define now_ms test_ticks
#else
static TickType_t now_ms;
#endif
static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;

TickType_t xTaskGetTickCount(void) { return now_ms; }

/* Scénario 9 : le temps compte aussi pour les calculs. Un échange dure XFER_MS sans occuper le processeur
 * (le DMA le mène, sa fin arrive par interruption), et chaque trame convertie coûte du temps à la tâche qui
 * la convertit : la liaison ne fait alors plus un tour en 3 ms que si elle calcule pendant l'échange. */
#define XFER_MS 3u
static struct {
    bool on;
    uint32_t frac_us;          /* temps de calcul pas encore compté, en microsecondes */
    bool pending;              /* un échange est en cours sur le bus */
    TickType_t due;            /* sa fin */
    uint32_t spk_us, phone_us; /* coût d'une trame convertie pour l'enceinte, et du téléphone */
} tm;
static void deliver(void);

static void burn_us(uint32_t us)
{
    tm.frac_us += us;
    while (tm.frac_us >= 1000u) {
        tm.frac_us -= 1000u;
        now_ms++;
        deliver();
    }
}

static bool runnable(int t)
{
    return tk[t].ready || (tk[t].on_notify && tk[t].notif) || (!tk[t].forever && (int32_t)(now_ms - tk[t].wake) >= 0);
}

/* Donne la main à la tâche prête la plus prioritaire ; avance le temps s'il n'y en a pas */
static void schedule(int me)
{
    int next;
    for (;;) {
        deliver();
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
    /* scénario 9 : il en a vraiment, 44 100 trames par seconde dans un anneau de 8 192 */
    bool ph_stream;
    uint32_t ph_x1000, ph_drop, ph_sent, ph_sent_all;
    TickType_t ph_at;
    /* test_son : le son vers l'enceinte suspendu (un téléphone se relie : rien n'est dû pendant ce temps), ou
     * la liaison Bluetooth bloquée (ce qui n'a pas pu partir reste dû, une demi-seconde au plus, et repart
     * ensuite à une fois et demie la vitesse) */
    bool hold, jam;
    uint32_t debt_x1000;
    uint64_t spk_got_all;
    /* test_son : le modem est occupé ailleurs (son Wi-Fi démarre) et ne se réarme que `slow_ms` après chaque
     * échange. La liaison tient, mais porte moins de son qu'il ne s'en joue (poste du 29/12/2026). */
    uint32_t slow_ms;
    TickType_t ready_due;
    bool ready_late;
    /* test_son : ce qu'il rattrape en plus de la vitesse normale après un blocage, en trames par seconde
     * (20 000 : une fois et demie la vitesse ; 2 205 : 1,05 fois, des paquets plus petits) */
    uint32_t catch_up;
} md = {.bt = true, .catch_up = 20000u};

static void md_phone_run(void)
{
    md.ph_x1000 += (now_ms - md.ph_at) * 44100u;
    md.ph_at = now_ms;
    if (md.ph_x1000 > 8192u * 1000u) {
        md.ph_drop += (md.ph_x1000 - 8192u * 1000u) / 1000u;   /* anneau plein : son du téléphone perdu */
        md.ph_x1000 = 8192u * 1000u;
    }
}

/* Le modem a joué depuis le dernier relevé */
static void md_spk_run(void)
{
    if (md.hold) {
        md.spk_at = now_ms;
        return;
    }
    if (md.jam) {
        md.debt_x1000 += (now_ms - md.spk_at) * 44100u;
        if (md.debt_x1000 > 22050u * 1000u)
            md.debt_x1000 = 22050u * 1000u;
        md.spk_at = now_ms;
        return;
    }
    uint32_t used = (now_ms - md.spk_at) * 44100u, more = (now_ms - md.spk_at) * md.catch_up;
    if (more > md.debt_x1000)
        more = md.debt_x1000;
    used += more;
    md.debt_x1000 -= more;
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
    return g == GPIOJ && pin == GPIO_PIN_11 && md_alive() && !md.ready_late ? GPIO_PIN_RESET : GPIO_PIN_SET;
}

void TIM8_UP_TIM13_IRQHandler(void);
void TIM1_CC_IRQHandler(void);
static void xfer_end(SPI_HandleTypeDef *h);

HAL_StatusTypeDef HAL_SPI_TransmitReceive_DMA(SPI_HandleTypeDef *h, const uint8_t *tx, uint8_t *rx, uint16_t n)
{
    static uint8_t in[BL_PACKET_SIZE];
    md.exchanges++;
    memcpy(in, tx, n);
    memset(rx, 0, n);
    if (md.spk && !tm.on)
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
        if (md.ph_stream) {
            md_phone_run();
            uint32_t have = md.ph_x1000 / 1000u, n = have < BL_PCM_MAX_FRAMES ? have : BL_PCM_MAX_FRAMES;
            r->frames = (uint8_t)n;
            r->rate = BL_RATE_44100;
            r->fill = (uint16_t)(have - n);
            md.ph_x1000 -= n * 1000u;
            md.ph_sent += n;
            md.ph_sent_all += n;
        }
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
                md.spk_got_all += c->frames;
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
    if (tm.on) {
        /* l'échange occupe le bus XFER_MS : sa fin arrivera par interruption (deliver) */
        tm.pending = true;
        tm.due = now_ms + XFER_MS;
        return HAL_OK;
    }
    xfer_end(h);
    return HAL_OK;
}

static void ready_edge_now(void);

static void xfer_end(SPI_HandleTypeDef *h)
{
    HAL_SPI_TxRxCpltCallback(h);
    if (md.slow_ms) {
        md.ready_late = true;       /* occupé ailleurs : PRÊT viendra plus tard (deliver) */
        md.ready_due = now_ms + md.slow_ms;
        return;
    }
    ready_edge_now();
}

static void ready_edge_now(void)
{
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
}

static void deliver(void)
{
    if (tm.pending && (int32_t)(now_ms - tm.due) >= 0) {
        tm.pending = false;
        xfer_end(&hspi);
    }
    if (md.ready_late && (int32_t)(now_ms - md.ready_due) >= 0) {
        md.ready_late = false;
        ready_edge_now();
    }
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
/* la radio a vu le modem manquer de son pour l'enceinte (btlink.c, peer_dry_watch) */
static unsigned disturbed, disturbed_ms;
void duoctl_disturbed(uint32_t ms, const char *what) { disturbed++; disturbed_ms = ms; }
/* test_son : une autre tâche retient celle de la liaison `link_hold` ms, une fois (l'écran, des lignes écrites
 * au journal par le port série) */
static uint32_t link_hold;
void btctl_tick(void)
{
    if (link_hold) {
        uint32_t ms = link_hold;
        link_hold = 0;
        vTaskDelay(ms);
    }
}
void btctl_get(btctl_status_t *s) { memset(s, 0, sizeof *s); }
#ifndef VRAI_BTSPK
void btspk_stats(btspk_stats_t *s) { memset(s, 0, sizeof *s); }
#endif
#ifndef VRAI_BTSPK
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
    if (tm.on)
        burn_us(m * tm.spk_us);
    return m;
}
bool btspk_restarting(void) { return false; }      /* (la vraie conversion : test_son) */
uint32_t btspk_dry_age_ms(void) { return UINT32_MAX; }
#else
/* La vraie conversion : son temps de calcul est compté, et ce qu'elle a converti aussi */
static uint64_t made_all;
uint32_t son_produce(int16_t *d, uint32_t m)
{
    uint32_t n = btspk_produce(d, m);
    made_all += n;
    if (tm.on)
        burn_us(n * tm.spk_us);
    return n;
}
#endif
static uint32_t ph_got, ph_got_all;
void btaudio_feed(const int16_t *p, uint32_t f, uint32_t r)
{
    ph_got += f;
    ph_got_all += f;
    if (tm.on)
        burn_us(f * tm.phone_us);
}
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
__attribute__((unused))   /* « test_son » ne met pas la liaison en veille */
static uint32_t suspend_wait(uint32_t max)
{
    TickType_t t0 = now_ms;
    while (!btlink_suspend() && now_ms - t0 < max)
        vTaskDelay(10);
    return now_ms - t0;
}

#ifdef VRAI_BTSPK
/* ---------------------------------------------------------------- test_son */

void (*test_tap)(const int16_t *, uint32_t);       /* la recopie de la sortie audio, que btspk.c demande */
static TickType_t tap_at;

/* La sortie audio joue : 480 trames toutes les 10 ms dans la recopie */
static void feed(void)
{
    static int16_t blk[480 * 2];
    while ((int32_t)(now_ms - tap_at) >= 10) {
        tap_at += 10;
        if (test_tap)
            test_tap(blk, 480);
    }
}

static void son(uint32_t ms)
{
    TickType_t t0 = now_ms;
    while (now_ms - t0 < ms) {
        vTaskDelay(1);
        feed();
    }
}

/* La sortie audio de la radio s'arrête `ms` (codec relancé : la station change de fréquence d'échantillonnage) :
 * rien n'arrive à la recopie pendant ce temps */
static void sans_son(uint32_t ms)
{
    TickType_t t0 = now_ms;
    while (now_ms - t0 < ms)
        vTaskDelay(1);
    tap_at = now_ms;
}

/* Retard du son entre la sortie audio de la radio et l'enceinte : ce qui attend chez la radio, plus ce qui
 * attend chez le modem */
static double retard(void)
{
    btspk_stats_t k;
    btspk_stats(&k);
    md_spk_run();
    return k.level / 48.0 + md.spk_x1000 / 1000.0 / 44.1;
}

/* Trames converties par la radio et jamais parties vers le modem */
static long long en_trop(void)
{
    return (long long)made_all - (long long)md.spk_got_all;
}

int main(void)
{
    pthread_mutex_lock(&mx);
    tk[MAIN].ready = true;
    md.min_hold = 0xFFFFFFFFu;
    md.off_ms = 400;
    btlink_init();
    btlink_resume();
    wait_up(10000);
    CHECK(ctl_up);
    tap_at = now_ms;
    btspk_init();
    btspk_enable(true);
    tm.on = true;
    tm.spk_us = tm.phone_us = 3;

    for (int phone = 0; phone < 2; phone++) {
        printf("%s\n", phone ? "enceinte et téléphone ensemble" : "enceinte seule");
        md.spk = spk_on = true;
        md.spk_x1000 = 0;
        md.spk_space_told = BL_SPK_RING_FRAMES;
        md.spk_at = md.ph_at = now_ms;
        md.ph_stream = phone;
        md.ph_x1000 = 0;
        long long base = en_trop();
        unsigned d0 = disturbed;
        son(20000);
        double r0 = retard();
        CHECK(disturbed == d0);     /* (anneau du modem vide au départ : ce n'est pas avoir manqué de son) */
        printf("   régime établi : retard %.1f ms, %lld trames converties d'avance\n", r0, en_trop() - base);
        /* (192 ms : 100 chez la radio, 93 chez le modem ; ce qui est converti d'avance tient dans un paquet) */
        CHECK(r0 > 180 && r0 < 205 && en_trop() - base >= 0 && en_trop() - base <= BL_PCM_MAX_FRAMES);

        /* 1. Liaison Bluetooth bloquée un instant, trente fois en une minute : le modem doit ce temps-là à
         * l'enceinte et vient le chercher ensuite, à une fois et demie la vitesse. Rien ne doit se perdre (le son
         * converti d'avance attend le paquet qui le prendra, celui resté dans la conversion aussi), et le retard
         * doit rester le même. Avec la radio 0.19 (« make avant »), enceinte et téléphone ensemble : 110 ms au
         * lieu de 190 après chaque blocage de 80 ms, pour des dizaines de secondes. */
        static const uint32_t blocage[] = {30, 40, 80, 200, 400};
        for (unsigned b = 0; b < sizeof blocage / sizeof blocage[0]; b++) {
            long long avant = en_trop(), pire = 0;
            double rmin = 1e9, rmax = 0;
            md.spk_dry = 0;
            for (int i = 0; i < 30; i++) {
                md.jam = true;
                son(blocage[b]);
                md.jam = false;
                son(1500);
                double r = retard();
                rmin = r < rmin ? r : rmin;
                rmax = r > rmax ? r : rmax;
                son(500 - blocage[b]);
                if (en_trop() - avant > pire)
                    pire = en_trop() - avant;
            }
            printf("   30 blocages de %u ms : %lld trames converties et jamais parties, retard de %.1f à %.1f ms 1,5 s après, "
                   "silence chez le modem %u ms\n", (unsigned)blocage[b], pire, rmin, rmax, md.spk_dry / 44100u);
            CHECK(pire <= BL_PCM_MAX_FRAMES);           /* (ce qui attend, pas ce qui est perdu) */
            CHECK(rmin > 175 && rmax < 210 && md.spk_dry == 0);
        }

        /* 2. Son vers l'enceinte suspendu le temps qu'un téléphone se relie (le modem ne prend plus rien), puis
         * repris : une seconde après, le retard est revenu à sa valeur, et il y reste */
        /* (deux fois : le modem 0.18 reprend avec son anneau plein de vieux son, le modem 0.19 le vide ;
         * et une suspension très courte, que seul le regard de la conversion peut rattraper) */
        static const uint32_t pause[] = {1500, 2500, 12000, 1500, 12000, 300};
        for (unsigned h = 0; h < sizeof pause / sizeof pause[0]; h++) {
            md.hold = true;
            son(pause[h]);
            md.hold = false;
            if (h == 3 || h == 4) {
                md_spk_run();
                md.spk_x1000 = 0;
                md.spk_space_told = BL_SPK_RING_FRAMES;
            }
            son(1000);
            double r1 = retard();
            son(9000);
            double r10 = retard();
            son(20000);
            double r30 = retard();
            printf("   suspendu %u ms%s : retard %.1f ms une seconde après la reprise, %.1f à 10 s, %.1f à 30 s\n", (unsigned)pause[h],
                   h == 3 || h == 4 ? ", anneau vidé à la reprise" : "", r1, r10, r30);
            CHECK(r1 > 175 && r1 < 210 && r10 > 180 && r10 < 205 && r30 > 180 && r30 < 205);
        }
        /* 3. Le modem est occupé ailleurs un instant (son Wi-Fi démarre) : il ne se réarme que 18 ms après
         * chaque échange. La liaison tient, mais porte trois fois moins de son qu'il ne s'en joue : son avance
         * fond, puis il envoie du silence à l'enceinte. Ce son-là est resté chez la radio ; à la reprise le
         * modem refait son avance, pas plus, et le reste était joué en retard pendant une demi-minute (poste du
         * 29/12/2026 : 63 ms de silence à l'allumage du Wi-Fi, l'enceinte ne jouait plus avec le poste). Il doit
         * être sauté : retard revenu une seconde et demie après. Et la radio doit avoir vu le modem à court de
         * son, pour faire mesurer de nouveau le retard de l'enceinte. */
        static const uint32_t lent[] = {120, 250, 400, 1000};
        for (unsigned b = 0; b < sizeof lent / sizeof lent[0]; b++) {
            son(3000);
            md_spk_run();
            md.spk_dry = 0;
            unsigned seen = disturbed;
            md.slow_ms = 18;
            son(lent[b]);
            md.slow_ms = 0;
            son(1500);
            double r = retard();
            uint32_t dry = md.spk_dry / 44100u;
            son(8500);
            double r10 = retard();
            printf("   modem occupé ailleurs %u ms : silence chez lui %u ms, retard %.1f ms 1,5 s après, %.1f à 10 s ; vu par la "
                   "radio %u fois (%u ms)\n", (unsigned)lent[b], (unsigned)dry, r, r10, disturbed - seen, disturbed_ms);
            CHECK(r > 175 && r < 210 && r10 > 180 && r10 < 205);
            CHECK(dry ? disturbed == seen + 1 : disturbed == seen);
        }
        /* 4. La tâche de liaison retenue 40 ms toutes les 900 ms pendant trois minutes (quelques lignes écrites
         * au journal, l'écran) : le modem ne vide pas son anneau, il n'y a rien à sauter, et la correction doit
         * continuer de tourner. Avec un regard relancé à chaque retenue, elle restait gelée : retard de 192 à
         * 217 ms, des sauts de 30 ms (relecture du 29/12/2026). */
        {
            son(5000);
            double rmin = 1e9, rmax = 0;
            unsigned seen = disturbed;
            for (int i = 0; i < 200; i++) {
                link_hold = 40;
                for (int k = 0; k < 4; k++) {
                    son(225);
                    double r = retard();
                    rmin = r < rmin ? r : rmin;
                    rmax = r > rmax ? r : rmax;
                }
            }
            printf("   liaison retenue 40 ms toutes les 900 ms, trois minutes : retard de %.1f à %.1f ms, vu par la radio %u fois\n",
                   rmin, rmax, disturbed - seen);
            CHECK(rmin > 140 && rmax < 205 && disturbed == seen);
        }
        /* 5. Blocage Bluetooth court (50 ms) rattrapé lentement, à 1,05 fois la vitesse : le modem doit ce son à
         * l'enceinte et vient le chercher ; le sauter faisait tomber le retard de 39 ms (relecture du 29/12/2026) */
        {
            son(3000);
            md.catch_up = 2205u;
            double rmin = 1e9;
            for (int i = 0; i < 10; i++) {
                md.jam = true;
                son(50);
                md.jam = false;
                son(1500);
                double r = retard();
                rmin = r < rmin ? r : rmin;
                son(1500);
            }
            md.catch_up = 20000u;
            printf("   10 blocages de 50 ms rattrapés à 1,05 fois la vitesse : retard au plus bas %.1f ms 1,5 s après\n", rmin);
            CHECK(rmin > 165);         /* (146 quand ce son était sauté) */
        }
        /* 6. La sortie audio de la radio s'arrête 400 ms (codec relancé pour une station à une autre fréquence
         * d'échantillonnage) : le modem manque de son, mais le retard revient de lui-même, et la radio ne fait
         * pas mesurer de nouveau l'enceinte pour cela (relecture du 29/12/2026 : un silence et un bip six
         * secondes après chaque changement de station) */
        {
            son(3000);
            md_spk_run();
            md.spk_dry = 0;
            unsigned seen = disturbed;
            sans_son(400);
            son(3000);
            double r = retard();
            printf("   sortie audio arrêtée 400 ms : silence chez le modem %u ms, retard %.1f ms trois secondes après, vu par la "
                   "radio %u fois\n", (unsigned)(md.spk_dry / 44100u), r, disturbed - seen);
            CHECK(md.spk_dry > 0 && r > 175 && r < 210 && disturbed == seen);
        }
        md.spk = spk_on = false;
        md.ph_stream = false;
        son(2000);
    }
    printf(fails ? "%d échec(s)\n" : "tout est bon\n", fails);
    return fails != 0;
}
#else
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
    /* (une demande par conversion au moins : le son préparé pendant un échange dispense parfois le paquet
     * suivant de convertir) */
    CHECK(spk_need_max >= 4000 && spk_produce_calls > 100 && spk_need_calls >= spk_produce_calls && spk_unannounced == 0);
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

    printf("9. enceinte et téléphone ensemble, le temps de calcul compté\n");
    /* Coûts d'une trame convertie, estimés sur le code de la carte, cœur à 200 MHz (pas mesurés : aucune
     * carte sur le banc) : 3 µs pour le son du téléphone ; pour celui de l'enceinte, 7 µs avec la table de
     * la radio 0.19 (en SDRAM), 12 µs quand l'écran se redessine et occupe cette mémoire. Le son doit passer
     * dans les deux sens à tous ces coûts : rien ne manque à l'enceinte, rien ne déborde chez le modem. */
    static const struct { const char *nom; uint32_t spk, phone; } cas[] = {
        {"écran au repos", 7, 3}, {"écran qui se redessine", 12, 3}, {"conversion de la radio 0.20", 3, 3}};
    for (unsigned c = 0; c < sizeof cas / sizeof cas[0]; c++) {
        md.spk = spk_on = true;
        md.spk_x1000 = 0;
        md.spk_space_told = BL_SPK_RING_FRAMES;
        md.spk_at = md.ph_at = now_ms;
        md.ph_stream = true;
        md.ph_x1000 = 0;
        tm.on = true;
        tm.frac_us = 0;
        tm.spk_us = cas[c].spk;
        tm.phone_us = cas[c].phone;
        vTaskDelay(3000);      /* le temps de remplir l'avance du modem */
        md_spk_run();
        md_phone_run();
        md.spk_min = 0xFFFFFFFFu;
        md.spk_max = md.spk_dry = md.spk_frames = md.ph_drop = md.ph_sent = 0;
        ph_got = 0;
        ex = md.exchanges;
        vTaskDelay(20000);
        md_spk_run();
        md_phone_run();
        printf("   %s (%u et %u µs par trame) : %u échanges par seconde ; enceinte : %u trames par seconde, "
               "%u ms de silence, avance du modem %u à %u trames ; téléphone : %u trames par seconde, %u perdues\n",
               cas[c].nom, (unsigned)cas[c].spk, (unsigned)cas[c].phone, (unsigned)((md.exchanges - ex) / 20), md.spk_frames / 20,
               md.spk_dry / 44100u, md.spk_min, md.spk_max, ph_got / 20, md.ph_drop);
        CHECK(md.spk_dry == 0 && md.spk_min >= 2048u);
        CHECK(md.spk_frames >= 20 * 44100u - 500 && md.spk_frames <= 20 * 44100u + 500);
        CHECK(md.ph_drop == 0 && ph_got >= 20 * 44100u - 500 && ph_got <= 20 * 44100u + 500);
        /* le téléphone se tait : son dernier paquet ne reste pas en attente dans la liaison */
        md.ph_stream = false;
        md.ph_x1000 = 0;
        vTaskDelay(50);
        CHECK(ph_got_all == md.ph_sent_all);
        tm.on = false;
        tm.pending = false;
        md.spk = spk_on = false;
        vTaskDelay(1000);
    }

    printf(fails ? "%d échec(s)\n" : "tout est bon\n", fails);
    return fails != 0;
}
#endif
