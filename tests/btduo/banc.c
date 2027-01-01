/* Banc « téléphone et enceinte ensemble » : le vrai bt.c du module et les vraies couches A2DP et
 * AVDTP de BTstack, sur Mac, face à des appareils simulés.
 *
 * Ce qui est vrai : esp32/main/bt.c, et dans BTstack a2dp*.c, avdtp*.c (signalisation, états,
 * points de flux) et avrcp*.c (commandes, volume de l'enceinte). Ce qui est simulé : tout ce qui est
 * dessous (L2CAP, recherche SDP, contrôleur), le temps (millisecondes comptées par le banc), le codec
 * SBC, et les appareils : un téléphone et des enceintes qui parlent AVDTP et AVRCP octet par octet,
 * chacune avec ses manies.
 *
 * Le banc ne dit donc rien de la radio (appel d'un appareil, cohabitation avec le Wi-Fi, rôles
 * maître/esclave) : seulement de ce que la pile et bt.c font des liaisons une fois établies.
 *
 * Chaque scénario tourne dans son propre processus : l'état de BTstack ne se remet pas à zéro, et
 * une assertion de BTstack (sur le module : un redémarrage) doit pouvoir terminer le scénario.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "audio.h"
#include "bt.h"
#include "sbclen.h"
#include "btlink_proto.h"
#include "btstack.h"
#include "btstack_port_esp32.h"
#include "classic/btstack_sbc_bluedroid.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "hci_dump_embedded_stdout.h"
#include "link.h"
#include "nvs.h"

static bool verbose;

/* ---------------------------------------------------------------- temps et travaux différés */

static uint32_t now = 1000;

typedef void (*job_fn)(void *a, uint32_t x, const uint8_t *d, uint16_t n);
typedef struct job {
    struct job *next;
    uint32_t at, order;
    job_fn fn;
    void *a;
    uint32_t x;
    uint16_t n;
    uint8_t d[];
} job_t;
static job_t *jobs;
static uint32_t job_order;
static btstack_timer_source_t *timers;

static void post(uint32_t delay, job_fn fn, void *a, uint32_t x, const uint8_t *d, uint16_t n)
{
    job_t *j = calloc(1, sizeof *j + n);
    j->at = now + delay;
    j->order = job_order++;
    j->fn = fn;
    j->a = a;
    j->x = x;
    j->n = n;
    if (n)
        memcpy(j->d, d, n);
    job_t **p = &jobs;
    while (*p && ((*p)->at < j->at || ((*p)->at == j->at && (*p)->order < j->order)))
        p = &(*p)->next;
    j->next = *p;
    *p = j;
}

/* Fait passer `ms` millisecondes : travaux et minuteries dans l'ordre de leur échéance */
static void run(uint32_t ms)
{
    uint32_t end = now + ms;
    for (;;) {
        btstack_timer_source_t *t = NULL;
        for (btstack_timer_source_t *i = timers; i; i = (btstack_timer_source_t *)i->item.next)
            if (!t || i->timeout < t->timeout)
                t = i;
        bool job_due = jobs && jobs->at <= end, timer_due = t && t->timeout <= end;
        if (!job_due && !timer_due)
            break;
        if (job_due && (!timer_due || jobs->at <= t->timeout)) {
            job_t *j = jobs;
            jobs = j->next;
            if (j->at > now)
                now = j->at;
            j->fn(j->a, j->x, j->d, j->n);
            free(j);
        } else {
            if (t->timeout > now)
                now = t->timeout;
            btstack_run_loop_remove_timer(t);
            t->process(t);
        }
    }
    now = end;
}

void btstack_run_loop_set_timer(btstack_timer_source_t *t, uint32_t ms)
{
    t->timeout = now + ms;
}

void btstack_run_loop_set_timer_handler(btstack_timer_source_t *t, void (*process)(btstack_timer_source_t *))
{
    t->process = process;
}

void btstack_run_loop_set_timer_context(btstack_timer_source_t *t, void *context)
{
    t->context = context;
}

void *btstack_run_loop_get_timer_context(btstack_timer_source_t *t)
{
    return t->context;
}

int btstack_run_loop_remove_timer(btstack_timer_source_t *t)
{
    for (btstack_timer_source_t **p = &timers; *p; p = (btstack_timer_source_t **)&(*p)->item.next)
        if (*p == t) {
            *p = (btstack_timer_source_t *)t->item.next;
            t->item.next = NULL;
            return 1;
        }
    return 0;
}

void btstack_run_loop_add_timer(btstack_timer_source_t *t)
{
    btstack_run_loop_remove_timer(t);
    t->item.next = (btstack_linked_item_t *)timers;
    timers = t;
}

uint32_t btstack_run_loop_get_time_ms(void)
{
    return now;
}

void btstack_run_loop_execute(void)
{
}

static void job_main(void *a, uint32_t x, const uint8_t *d, uint16_t n)
{
    (void)x, (void)d, (void)n;
    btstack_context_callback_registration_t *r = a;
    r->callback(r->context);
}

void btstack_run_loop_execute_on_main_thread(btstack_context_callback_registration_t *r)
{
    post(0, job_main, r, 0, NULL, 0);
}

/* ---------------------------------------------------------------- traces, assertions */

void banc_log(char level, const char *tag, const char *fmt, ...)
{
    if (!verbose)
        return;
    va_list ap;
    va_start(ap, fmt);
    printf("      %7u %c %s: ", (unsigned)now, level, tag);
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}

void hci_dump_log(int level, const char *fmt, ...)
{
    if (!verbose || !getenv("BANC_PILE"))
        return;
    va_list ap;
    va_start(ap, fmt);
    printf("      %7u %d pile: ", (unsigned)now, level);
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}

void hci_dump_init(const hci_dump_t *impl)
{
    (void)impl;
}

void hci_dump_enable_packet_log(bool on)
{
    (void)on;
}

const hci_dump_t *hci_dump_embedded_stdout_get_instance(void)
{
    return NULL;
}

#define EXIT_ASSERT 99

void banc_assert(const char *file, int line)
{
    const char *base = strrchr(file, '/');
    printf("    ARRÊT : assertion de BTstack, %s ligne %d (sur le module : redémarrage)\n", base ? base + 1 : file, line);
    fflush(stdout);
    _exit(EXIT_ASSERT);
}

/* ---------------------------------------------------------------- ce que bt.c dit à la radio */

#define EV_MAX 400
static char evs[EV_MAX][BL_MSG_MAX];
static uint32_t ev_at[EV_MAX];
static int n_evs;

/* bt.c fait dire ce qu'il reste de mémoire quand le Bluetooth démarre (memoire.c du module) */
void memoire_note(unsigned what)
{
    (void)what;
}

/* Son dû à l'enceinte depuis le repère et qu'elle n'a pas reçu, en ms, à l'instant du dernier « MIC REFAIRE » */
static const int *ref_frames;       /* trames SBC reçues par l'enceinte (de 128 échantillons, à 44,1 kHz) */
static int ref_frames0, redo_behind;
static uint32_t ref_at;

void link_event(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    char m[BL_MSG_MAX];
    vsnprintf(m, sizeof m, fmt, ap);
    va_end(ap);
    if (ref_frames && !strncmp(m, "MIC REFAIRE", 11))
        redo_behind = (int)(now - ref_at) - (*ref_frames - ref_frames0) * 1280 / 441;
    if (verbose)
        printf("      %7u → radio : %s\n", (unsigned)now, m);
    if (n_evs < EV_MAX) {
        ev_at[n_evs] = now;
        snprintf(evs[n_evs++], BL_MSG_MAX, "%s", m);
    }
}

/* Nombre d'événements commençant par `prefix` depuis l'indice `from` */
static int seen_from(int from, const char *prefix)
{
    int n = 0;
    for (int i = from; i < n_evs; i++)
        n += !strncmp(evs[i], prefix, strlen(prefix));
    return n;
}

static int seen(const char *prefix)
{
    return seen_from(0, prefix);
}

/* Instant du premier événement commençant par `prefix` à partir de `from`, 0 s'il n'y en a pas */
static uint32_t when_from(int from, const char *prefix)
{
    for (int i = from; i < n_evs; i++)
        if (!strncmp(evs[i], prefix, strlen(prefix)))
            return ev_at[i];
    return 0;
}

static const char *last(const char *prefix)
{
    for (int i = n_evs - 1; i >= 0; i--)
        if (!strncmp(evs[i], prefix, strlen(prefix)))
            return evs[i];
    return "";
}

/* ---------------------------------------------------------------- tampons de son */

struct audio_ring {
    uint32_t in, out;
};
static struct audio_ring ring_phone, ring_spk;
audio_ring_t *const audio_phone = &ring_phone, *const audio_spk = &ring_spk;

void audio_set_rate(uint32_t hz)
{
    (void)hz;
}

void audio_write(audio_ring_t *r, const uint8_t *pcm, uint32_t bytes)
{
    (void)pcm;
    r->in += bytes / 4;
}

uint32_t audio_read(audio_ring_t *r, uint8_t *dst, uint32_t max_frames)
{
    memset(dst, 0, max_frames * 4u);
    r->out += max_frames;
    return max_frames;
}

void audio_flush(audio_ring_t *r)
{
    (void)r;
}

uint32_t audio_level(const audio_ring_t *r)
{
    (void)r;
    return 4096;
}

/* ---------------------------------------------------------------- codec SBC (factice) */

static int sbc_decoded;      /* paquets du téléphone arrivés jusqu'au décodeur */
static void (*pcm_cb)(int16_t *, int, int, int, void *);

/* Longueur d'une trame au débit réglé, comme le vrai encodeur (sbclen.h, vérifié face à lui par test_sbc.c) :
 * 119 octets au bitpool 53, 83 au bitpool 35 */
static uint16_t enc_frame = 119;
static int enc_configs;
static uint8_t enc_configure(void *c, btstack_sbc_mode_t m, uint8_t blocks, uint8_t subbands,
                             btstack_sbc_allocation_method_t a, uint16_t rate, uint8_t bitpool, btstack_sbc_channel_mode_t cm)
{
    (void)c, (void)m, (void)a, (void)rate;
    enc_frame = sbc_frame_len(blocks, subbands, cm, bitpool);
    enc_configs++;
    return 0;
}

static uint16_t enc_frames(void *c)
{
    (void)c;
    return 128;
}

/* Comme le vrai encodeur : la longueur d'une trame n'est connue qu'après en avoir encodé une. Celui-ci
 * rendait 119 d'emblée, et cachait la division par zéro qui arrêtait le module (test_sbc.c). */
static bool enc_started;
static uint16_t enc_len(void *c)
{
    (void)c;
    return enc_started ? enc_frame : 0;
}

static uint8_t enc_encode(void *c, const int16_t *in, uint8_t *out)
{
    (void)c, (void)in;
    memset(out, 0x9C, enc_frame);
    enc_started = true;
    return 0;
}

const btstack_sbc_encoder_t *btstack_sbc_encoder_bluedroid_init_instance(btstack_sbc_encoder_bluedroid_t *ctx)
{
    static const btstack_sbc_encoder_t e = {enc_configure, enc_frames, enc_len, enc_encode};
    (void)ctx;
    enc_started = false;
    return &e;
}

static void dec_configure(void *c, btstack_sbc_mode_t m, void (*cb)(int16_t *, int, int, int, void *), void *ctx)
{
    (void)c, (void)m, (void)ctx;
    pcm_cb = cb;
}

static void dec_decode(void *c, uint8_t flag, const uint8_t *buf, uint16_t size)
{
    (void)c, (void)flag, (void)buf, (void)size;
    static int16_t pcm[128 * 2];
    sbc_decoded++;
    if (pcm_cb)
        pcm_cb(pcm, 128, 2, 44100, NULL);
}

const btstack_sbc_decoder_t *btstack_sbc_decoder_bluedroid_init_instance(btstack_sbc_decoder_bluedroid_t *ctx)
{
    static const btstack_sbc_decoder_t d = {dec_configure, dec_decode};
    (void)ctx;
    return &d;
}

/* ---------------------------------------------------------------- mémoire des réglages */

static struct {
    uint8_t role;
    uint8_t spk[6];
    char name[40];
} nv;

esp_err_t nvs_open(const char *ns, int mode, nvs_handle_t *h)
{
    (void)ns, (void)mode;
    *h = 1;
    return ESP_OK;
}

esp_err_t nvs_get_u8(nvs_handle_t h, const char *key, uint8_t *v)
{
    (void)h, (void)key;
    *v = nv.role;
    return ESP_OK;
}

esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *v, size_t *len)
{
    (void)h, (void)key;
    memcpy(v, nv.spk, 6);
    *len = 6;
    return ESP_OK;
}

esp_err_t nvs_get_str(nvs_handle_t h, const char *key, char *v, size_t *len)
{
    (void)h, (void)key;
    snprintf(v, *len, "%s", nv.name);
    return ESP_OK;
}

esp_err_t nvs_set_u8(nvs_handle_t h, const char *key, uint8_t v)
{
    (void)h, (void)key;
    nv.role = v;
    return ESP_OK;
}

esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *v, size_t len)
{
    (void)h, (void)key;
    memcpy(nv.spk, v, len < 6 ? len : 6);
    return ESP_OK;
}

esp_err_t nvs_set_str(nvs_handle_t h, const char *key, const char *v)
{
    (void)h, (void)key;
    snprintf(nv.name, sizeof nv.name, "%s", v);
    return ESP_OK;
}

esp_err_t nvs_commit(nvs_handle_t h)
{
    (void)h;
    return ESP_OK;
}

void nvs_close(nvs_handle_t h)
{
    (void)h;
}

/* ---------------------------------------------------------------- FreeRTOS réduit */

struct banc_queue {
    unsigned size, n;
    char items[16][64];
};

QueueHandle_t xQueueCreate(unsigned n, unsigned size)
{
    (void)n;
    struct banc_queue *q = calloc(1, sizeof *q);
    q->size = size;
    return q;
}

BaseType_t xQueueSend(QueueHandle_t q, const void *item, TickType_t wait)
{
    (void)wait;
    if (q->n == 16)
        return pdFALSE;
    memcpy(q->items[q->n++], item, q->size);
    return pdTRUE;
}

BaseType_t xQueueReceive(QueueHandle_t q, void *item, TickType_t wait)
{
    (void)wait;
    if (!q->n)
        return pdFALSE;
    memcpy(item, q->items[0], q->size);
    memmove(q->items[0], q->items[1], (size_t)(--q->n) * sizeof q->items[0]);
    return pdTRUE;
}

UBaseType_t uxQueueMessagesWaiting(QueueHandle_t q)
{
    return q->n;
}

BaseType_t xTaskCreatePinnedToCore(void (*fn)(void *), const char *name, unsigned stack, void *arg, unsigned prio,
                                   TaskHandle_t *out, int core)
{
    (void)name, (void)stack, (void)prio, (void)core;
    *out = (TaskHandle_t)(uintptr_t)1;
    fn(arg);     /* bt_task : met la pile en place ; ici sa boucle rend la main tout de suite */
    return pdTRUE;
}

uint8_t btstack_init(void)
{
    return 0;
}

/* ---------------------------------------------------------------- contrôleur, GAP */

static btstack_packet_callback_registration_t *hci_handlers;
static uint32_t cod_now;
static int cod_writes;
static int role_switch_allowed = 1;      /* dernier réglage de gap_set_allow_role_switch */
static int role_requests;                /* demandes « devenir maître » */
static int keys_dropped;

static void hci_emit(uint8_t *e, uint16_t n)
{
    for (btstack_packet_callback_registration_t *r = hci_handlers; r; r = (btstack_packet_callback_registration_t *)r->item.next)
        r->callback(HCI_EVENT_PACKET, 0, e, n);
}

void hci_add_event_handler(btstack_packet_callback_registration_t *r)
{
    r->item.next = (btstack_linked_item_t *)hci_handlers;
    hci_handlers = r;
}

static void job_state(void *a, uint32_t x, const uint8_t *d, uint16_t n)
{
    (void)a, (void)d, (void)n;
    uint8_t e[3] = {BTSTACK_EVENT_STATE, 1, (uint8_t)x};
    hci_emit(e, sizeof e);
}

int hci_power_control(HCI_POWER_MODE mode)
{
    post(50, job_state, NULL, mode == HCI_POWER_ON ? HCI_STATE_WORKING : HCI_STATE_OFF, NULL, 0);
    return 0;
}

void hci_set_master_slave_policy(uint8_t policy)
{
    (void)policy;
}

void hci_set_inquiry_mode(inquiry_mode_t mode)
{
    (void)mode;
}

void gap_set_class_of_device(uint32_t cod)
{
    cod_now = cod;
    cod_writes++;
}

void gap_set_local_name(const char *name)
{
    (void)name;
}

void gap_ssp_set_io_capability(int cap)
{
    (void)cap;
}

void gap_set_page_timeout(uint16_t t)
{
    (void)t;
}

void gap_discoverable_control(uint8_t enable)
{
    (void)enable;
}

void gap_connectable_control(uint8_t enable)
{
    (void)enable;
}

void gap_local_bd_addr(bd_addr_t a)
{
    static const bd_addr_t me = {0x24, 0x6F, 0x28, 0x1A, 0x98, 0x02};
    memcpy(a, me, 6);
}

void gap_drop_link_key_for_bd_addr(bd_addr_t a)
{
    (void)a;
    keys_dropped++;
}

int gap_remote_name_request(const bd_addr_t a, uint8_t mode, uint16_t offset)
{
    (void)a, (void)mode, (void)offset;
    return 0;
}

int gap_pin_code_response(const bd_addr_t a, const char *pin)
{
    (void)a, (void)pin;
    return 0;
}

int gap_ssp_confirmation_response(const bd_addr_t a)
{
    (void)a;
    return 0;
}

int gap_inquiry_start(uint8_t duration)
{
    (void)duration;
    return 0;
}

int gap_inquiry_stop(void)
{
    return 0;
}

void gap_set_allow_role_switch(bool allow)
{
    role_switch_allowed = allow;
}

uint8_t gap_request_role(const bd_addr_t a, hci_role_t role)
{
    (void)a;
    role_requests += role == HCI_ROLE_MASTER;
    return 0;
}

hci_role_t gap_get_role(hci_con_handle_t h)
{
    (void)h;
    return HCI_ROLE_SLAVE;
}

gap_security_level_t gap_get_security_level(void)
{
    return LEVEL_2;
}

void l2cap_init(void)
{
}

void sdp_init(void)
{
}

uint8_t sdp_register_service(const uint8_t *record)
{
    (void)record;
    return 0;
}

uint32_t sdp_create_service_record_handle(void)
{
    static uint32_t h = 0x10000;
    return ++h;
}

/* ---------------------------------------------------------------- appareils simulés */

enum { CMD = 0, GREJ = 1, ACC = 2, REJ = 3 };
enum {
    SI_DISCOVER = 1, SI_GETCAP, SI_SETCONF, SI_GETCONF, SI_RECONF, SI_OPEN, SI_START, SI_CLOSE,
    SI_SUSPEND, SI_ABORT, SI_SEC, SI_GETALLCAP, SI_DELAY
};
typedef enum { INI_NONE, INI_PHONE, INI_PROBE, INI_SELFCONF } ini_t;
/* La commande AVRCP de l'appareil : absente, volume absolu accepté, refusé (pas prévu), sans réponse */
typedef enum { AV_NONE, AV_OK, AV_REFUSE, AV_MUTE } av_t;

typedef struct chan chan_t;

typedef struct remote {
    const char *name;
    bd_addr_t addr;
    uint32_t cod;
    bool is_phone;          /* émetteur de son (son point de flux est une source) ; sinon une enceinte */
    /* manies */
    bool absent;            /* éteinte : l'appel n'aboutit pas */
    bool l2cap_busy;        /* refuse la liaison AVDTP faute de place (0x67) : elle sert un autre appareil */
    bool sep_in_use;        /* annonce son récepteur déjà pris (enceinte à deux liaisons, en service) */
    bool refuse_setconf;    /* refuse notre configuration (0x29), comme une enceinte qui cherche sa jumelle */
    ini_t ini;              /* ce qu'elle entreprend d'elle-même dès que la signalisation est ouverte */
    bool probe_sinks_only;  /* INI_PROBE : n'interroge que nos récepteurs */
    bool tws;               /* INI_PROBE : puis tente de configurer notre récepteur (paire stéréo) */
    bool no_caps;           /* INI_PROBE : sans demander les capacités d'abord */
    bool hangup;            /* raccroche si une de ses demandes reste sans réponse */
    bool send_media;        /* téléphone : envoie du son une fois le flux démarré */
    av_t avrcp;
    uint32_t avrcp_opens;   /* elle ouvre elle-même la commande, ce délai après la signalisation ; 0 : non */
    uint32_t avrcp_lag;     /* temps que prend la recherche SDP de sa commande */
    uint32_t lag;           /* délai de chacun de ses messages */
    uint32_t rsp_lag;       /* délai de ses réponses, s'il diffère */
    uint32_t first_lag;     /* délai avant sa première demande */
    uint32_t page_ms;       /* temps pour la joindre la première fois */
    /* état */
    bool acl;
    int acl_out;            /* paquets confiés au contrôleur pour lui, pas encore passés (morceaux de 1021 octets) */
    chan_t *sig, *media, *ctl;
    uint8_t label, pending;
    int step, probe_idx, n_our;
    struct {
        uint8_t seid;
        bool in_use, sink;
    } our[8];
    uint8_t target;
    bool configured, opened, started;       /* ce que NOUS lui avons fait, comme initiateur */
    bool we_are_configured, streaming;      /* ce qu'ELLE nous a fait, comme initiatrice */
    /* constats */
    int rx_media;           /* paquets de son reçus de nous */
    int bad_media, media_frames;    /* dont mal formés ; trames SBC reçues en tout */
    int frame_len;                  /* longueur des trames du dernier paquet */
    int unanswered;         /* ses demandes restées sans réponse */
    int stray;              /* réponses reçues sans demande en cours : destinées à un autre */
    int rejected;           /* ses demandes refusées par nous */
    uint8_t rejected_si, reject_code;
    int setconf_refused;    /* nos configurations qu'elle a refusées */
    int closed;             /* fins de liaison de signalisation */
    int volume;             /* son volume propre, 0 à 127 */
    int vol_cmds;           /* demandes de volume reçues */
    bool ini_done;
} remote_t;

#define NREMOTE 4
static remote_t *remotes[NREMOTE];
static int n_remotes;

static remote_t *remote_new(const char *name, const char *addr, bool phone)
{
    remote_t *r = calloc(1, sizeof *r);
    r->name = name;
    sscanf_bd_addr(addr, r->addr);
    r->is_phone = phone;
    r->cod = phone ? 0x5A020C : 0x240414;
    r->lag = 4;
    r->first_lag = 10;
    r->page_ms = 600;
    r->volume = 48;
    remotes[n_remotes++] = r;
    return r;
}

/* Numéro de sa liaison radio */
static uint16_t remote_handle(const remote_t *r)
{
    int i = 0;
    while (i < n_remotes && remotes[i] != r)
        i++;
    return (uint16_t)(0x80 + i);
}

static remote_t *remote_by_addr(const bd_addr_t a)
{
    for (int i = 0; i < n_remotes; i++)
        if (!memcmp(remotes[i]->addr, a, 6))
            return remotes[i];
    return NULL;
}

/* ---------------------------------------------------------------- L2CAP simulé */

struct chan {
    uint16_t cid;           /* 0 : libre */
    uint16_t psm;
    remote_t *dev;
    btstack_packet_handler_t handler;
    bool open, incoming, cansend;
};
#define NCHAN 32
static chan_t chans[NCHAN];
static uint16_t next_cid = 0x40;
static btstack_packet_handler_t avdtp_service, avctp_service;
static uint8_t out_buf[2048];
static uint16_t spk_mtu = 895;      /* taille de paquet que l'enceinte accepte */

static chan_t *chan_new(remote_t *dev, btstack_packet_handler_t handler, bool incoming, uint16_t psm)
{
    for (int i = 0; i < NCHAN; i++)
        if (!chans[i].cid) {
            chans[i] = (chan_t){.cid = next_cid++, .psm = psm, .dev = dev, .handler = handler, .incoming = incoming};
            return &chans[i];
        }
    abort();
}

static chan_t *chan_by_cid(uint32_t cid)
{
    for (int i = 0; i < NCHAN; i++)
        if (chans[i].cid && chans[i].cid == cid)
            return &chans[i];
    return NULL;
}

static void chan_free(chan_t *c)
{
    if (c->dev->sig == c)
        c->dev->sig = NULL;
    if (c->dev->media == c)
        c->dev->media = NULL;
    if (c->dev->ctl == c)
        c->dev->ctl = NULL;
    c->cid = 0;
}

static void remote_on_channel(remote_t *r, chan_t *c);
static void remote_rx(remote_t *r, chan_t *c, const uint8_t *d, uint16_t n);
static void remote_on_closed(remote_t *r, chan_t *c);

static void emit_opened(chan_t *c, uint8_t status)
{
    uint8_t e[26] = {L2CAP_EVENT_CHANNEL_OPENED, 24, status};
    reverse_bd_addr(c->dev->addr, &e[3]);
    little_endian_store_16(e, 9, remote_handle(c->dev));
    little_endian_store_16(e, 11, c->psm);
    little_endian_store_16(e, 13, c->cid);
    little_endian_store_16(e, 15, c->cid + 0x100);
    little_endian_store_16(e, 17, 1691);
    little_endian_store_16(e, 19, c->dev->is_phone ? 895 : spk_mtu);
    e[23] = c->incoming;
    c->handler(HCI_EVENT_PACKET, c->cid, e, sizeof e);
}

static void job_out_result(void *a, uint32_t cid, const uint8_t *d, uint16_t n)
{
    (void)a, (void)d, (void)n;
    chan_t *c = chan_by_cid(cid);
    if (!c)
        return;
    remote_t *r = c->dev;
    uint8_t status = r->absent ? ERROR_CODE_PAGE_TIMEOUT : r->l2cap_busy && c->psm == BLUETOOTH_PSM_AVDTP ? L2CAP_CONNECTION_RESPONSE_RESULT_REFUSED_RESOURCES : 0;
    if (status) {
        btstack_packet_handler_t h = c->handler;
        chan_t copy = *c;
        chan_free(c);
        copy.handler = h;
        emit_opened(&copy, status);
        return;
    }
    r->acl = true;
    c->open = true;
    remote_on_channel(r, c);
    emit_opened(c, 0);
}

uint8_t l2cap_register_service(btstack_packet_handler_t handler, uint16_t psm, uint16_t mtu, gap_security_level_t level)
{
    (void)mtu, (void)level;
    if (psm == BLUETOOTH_PSM_AVDTP)
        avdtp_service = handler;
    if (psm == BLUETOOTH_PSM_AVCTP)
        avctp_service = handler;
    return 0;
}

uint8_t l2cap_create_channel(btstack_packet_handler_t handler, bd_addr_t address, uint16_t psm, uint16_t mtu, uint16_t *out_cid)
{
    (void)mtu;
    remote_t *r = remote_by_addr(address);
    if (!r) {
        printf("    banc : appel d'une adresse inconnue\n");
        abort();
    }
    chan_t *c = chan_new(r, handler, false, psm);
    if (out_cid)
        *out_cid = c->cid;
    post(r->absent ? 5120 : r->acl ? 8 : r->page_ms, job_out_result, NULL, c->cid, NULL, 0);
    return 0;
}

static void job_accepted(void *a, uint32_t cid, const uint8_t *d, uint16_t n)
{
    (void)a, (void)d, (void)n;
    chan_t *c = chan_by_cid(cid);
    if (!c)
        return;
    c->open = true;
    emit_opened(c, 0);
    remote_on_channel(c->dev, c);
}

void l2cap_accept_connection(uint16_t cid)
{
    post(2, job_accepted, NULL, cid, NULL, 0);
}

void l2cap_decline_connection(uint16_t cid)
{
    chan_t *c = chan_by_cid(cid);
    if (c)
        chan_free(c);
}

static void job_closed(void *a, uint32_t cid, const uint8_t *d, uint16_t n)
{
    (void)a, (void)d, (void)n;
    chan_t *c = chan_by_cid(cid);
    if (!c)
        return;
    uint8_t e[4] = {L2CAP_EVENT_CHANNEL_CLOSED, 2};
    little_endian_store_16(e, 2, c->cid);
    btstack_packet_handler_t h = c->handler;
    remote_t *r = c->dev;
    remote_on_closed(r, c);
    chan_free(c);
    h(HCI_EVENT_PACKET, (uint16_t)cid, e, sizeof e);
}

uint8_t l2cap_disconnect(uint16_t cid)
{
    post(3, job_closed, NULL, cid, NULL, 0);
    return 0;
}

/* Le contrôleur et la liaison radio. Un paquet confié au contrôleur pour une enceinte y reste jusqu'à ce qu'elle
 * l'ait reçu : `air_ms` en temps ordinaire, et pas avant `air_hold_until` quand plus rien ne passe ; les paquets
 * passent dans l'ordre. Il en garde `ctrl_slots` au plus ; au-delà, la pile ne donne plus la main (« can send
 * now »). Comme la vraie pile, le banc compte les paquets en route par liaison, de toute sorte (son et
 * signalisation), par morceaux de 1021 octets, et annonce ceux qui sont passés (« Number Of Completed
 * Packets ») : bt.c lit l'un et l'autre. */
static uint32_t air_ms = 1, air_hold_until, air_last;
static uint32_t cansend_delay;              /* la pile fait attendre la main ce temps à chaque paquet (ms) */
static uint32_t air_serial_ms;              /* liaison lente : un paquet à la fois, chacun ce temps après le précédent */
static uint32_t air_busy_every, air_busy_ms;    /* la radio du module est prise ailleurs ce temps, tous les tant */
static uint32_t air_jitter;                 /* chaque paquet est gardé 0 à tant de ms de plus, au hasard */
static unsigned air_rnd_state = 2027;

static unsigned air_rnd(unsigned n)
{
    air_rnd_state = air_rnd_state * 1103515245u + 12345u;
    return n ? (air_rnd_state >> 8) % n : 0;
}
static int ctrl_slots = 8, ctrl_in_max;
static bool nocp_off;                       /* les comptes rendus du contrôleur n'arrivent pas jusqu'à bt.c */
static uint32_t spk_rx_at, spk_rx_gap;      /* dernier paquet de son reçu par l'enceinte, plus long écart entre deux */

static void air_hold(uint32_t ms)
{
    air_hold_until = now + ms;
}

#define ACL_PARTS(len) (((int)(len) + 4 + 1020) / 1021)     /* (en-tête L2CAP de 4 octets) */

hci_connection_t *hci_connection_for_bd_addr_and_type(const bd_addr_t addr, bd_addr_type_t type)
{
    static hci_connection_t c;
    remote_t *r = remote_by_addr(addr);
    if (type != BD_ADDR_TYPE_ACL || !r || !r->acl)
        return NULL;
    c.con_handle = remote_handle(r);
    c.num_packets_sent = (uint8_t)r->acl_out;
    return &c;
}

static void job_to_remote(void *a, uint32_t cid, const uint8_t *d, uint16_t n)
{
    remote_t *r = a;
    chan_t *c = chan_by_cid(cid);
    if (!r->is_phone && (int32_t)(air_hold_until - now) > 0) {
        /* plus rien ne passe : ce paquet, déjà en route quand le trou a commencé, attend sa fin lui aussi */
        post(air_hold_until - now, job_to_remote, a, cid, d, n);
        return;
    }
    /* passé : la pile met son compte à jour, puis l'annonce. L2CAP l'apprend avant bt.c (il s'est inscrit le
     * premier) et donne aussitôt la main à qui l'attendait : le paquet suivant part avant que bt.c ait reçu
     * le compte rendu. */
    r->acl_out -= ACL_PARTS(n);
    for (int i = 0; i < NCHAN && !cansend_delay; i++)
        if (chans[i].cid && chans[i].dev == r && chans[i].cansend && !r->is_phone && r->acl_out < ctrl_slots) {
            chans[i].cansend = false;
            uint8_t ce[4] = {L2CAP_EVENT_CAN_SEND_NOW, 2};
            little_endian_store_16(ce, 2, chans[i].cid);
            chans[i].handler(HCI_EVENT_PACKET, chans[i].cid, ce, sizeof ce);
        }
    uint8_t e[7] = {HCI_EVENT_NUMBER_OF_COMPLETED_PACKETS, 5, 1};
    little_endian_store_16(e, 3, remote_handle(r));
    little_endian_store_16(e, 5, (uint16_t)ACL_PARTS(n));
    if (!nocp_off)
        hci_emit(e, sizeof e);
    if (!c || !c->open || c->dev != r)
        return;
    if (c == r->media && !r->is_phone) {
        if (spk_rx_at && now - spk_rx_at > spk_rx_gap)
            spk_rx_gap = now - spk_rx_at;
        spk_rx_at = now;
    }
    remote_rx(r, c, d, n);
}

uint8_t l2cap_send(uint16_t cid, const uint8_t *data, uint16_t len)
{
    chan_t *c = chan_by_cid(cid);
    if (!c || !c->open)
        return L2CAP_LOCAL_CID_DOES_NOT_EXIST;
    remote_t *r = c->dev;
    uint32_t delay = 1;
    r->acl_out += ACL_PARTS(len);
    if (!r->is_phone) {
        if (r->acl_out > ctrl_in_max)
            ctrl_in_max = r->acl_out;
        uint32_t t = now + air_ms + air_rnd(air_jitter ? air_jitter + 1 : 0);
        if (air_serial_ms)
            t = ((int32_t)(air_last - now) > 0 ? air_last : now) + air_serial_ms;
        if ((int32_t)(air_last - t) > 0)
            t = air_last;               /* dans l'ordre */
        if (air_busy_every && t % air_busy_every < air_busy_ms)
            t += air_busy_ms - t % air_busy_every;
        if ((int32_t)(air_hold_until - t) > 0)
            t = air_hold_until;
        air_last = t;
        delay = t - now;
    }
    post(delay, job_to_remote, r, cid, data, len);
    return 0;
}

void l2cap_reserve_packet_buffer(void)
{
}

uint8_t *l2cap_get_outgoing_buffer(void)
{
    return out_buf;
}

uint8_t l2cap_send_prepared(uint16_t cid, uint16_t len)
{
    return l2cap_send(cid, out_buf, len);
}

static void job_cansend(void *a, uint32_t cid, const uint8_t *d, uint16_t n)
{
    (void)a, (void)d, (void)n;
    chan_t *c = chan_by_cid(cid);
    if (!c || !c->cansend)
        return;     /* (déjà donnée, à l'arrivée d'un compte rendu du contrôleur) */
    if (!c->dev->is_phone && c->dev->acl_out >= ctrl_slots) {
        post(1, job_cansend, NULL, cid, NULL, 0);   /* le contrôleur est plein : la main attend qu'il se vide */
        return;
    }
    c->cansend = false;
    uint8_t e[4] = {L2CAP_EVENT_CAN_SEND_NOW, 2};
    little_endian_store_16(e, 2, c->cid);
    c->handler(HCI_EVENT_PACKET, c->cid, e, sizeof e);
}

uint8_t l2cap_request_can_send_now_event(uint16_t cid)
{
    chan_t *c = chan_by_cid(cid);
    if (!c)
        return L2CAP_LOCAL_CID_DOES_NOT_EXIST;
    if (!c->cansend) {
        c->cansend = true;
        post(cansend_delay, job_cansend, NULL, cid, NULL, 0);
    }
    return 0;
}

bool l2cap_can_send_packet_now(uint16_t cid)
{
    (void)cid;
    return true;
}

uint16_t l2cap_get_remote_mtu_for_local_cid(uint16_t cid)
{
    chan_t *c = chan_by_cid(cid);
    return c && !c->dev->is_phone ? spk_mtu : 895;
}

uint16_t l2cap_max_mtu(void)
{
    return 1691;
}

static void job_to_local(void *a, uint32_t cid, const uint8_t *d, uint16_t n)
{
    (void)a;
    chan_t *c = chan_by_cid(cid);
    if (!c || !c->open)
        return;
    static uint8_t buf[2048];
    memcpy(buf, d, n);
    c->handler(L2CAP_DATA_PACKET, c->cid, buf, n);
}

static void remote_send(remote_t *r, chan_t *c, const uint8_t *d, uint16_t n, uint32_t delay)
{
    if (c)
        post(delay ? delay : r->lag, job_to_local, NULL, c->cid, d, n);
}

/* L'appareil ouvre un canal vers nous : AVDTP, ou la commande (AVCTP) si x le dit */
static void job_incoming(void *a, uint32_t x, const uint8_t *d, uint16_t n)
{
    (void)d, (void)n;
    remote_t *r = a;
    uint16_t psm = x ? (uint16_t)x : BLUETOOTH_PSM_AVDTP;
    btstack_packet_handler_t service = psm == BLUETOOTH_PSM_AVCTP ? avctp_service : avdtp_service;
    if (psm == BLUETOOTH_PSM_AVCTP && (r->ctl || !r->acl))
        return;
    if (!r->acl) {
        uint8_t e[12] = {HCI_EVENT_CONNECTION_REQUEST, 10};
        reverse_bd_addr(r->addr, &e[2]);
        little_endian_store_24(e, 8, r->cod);
        e[11] = 1;
        hci_emit(e, sizeof e);
        r->acl = true;
    }
    chan_t *c = chan_new(r, service, true, psm);
    uint8_t e[16] = {L2CAP_EVENT_INCOMING_CONNECTION, 14};
    reverse_bd_addr(r->addr, &e[2]);
    little_endian_store_16(e, 8, remote_handle(r));
    little_endian_store_16(e, 10, psm);
    little_endian_store_16(e, 12, c->cid);
    little_endian_store_16(e, 14, c->cid + 0x100);
    service(HCI_EVENT_PACKET, c->cid, e, sizeof e);
}

static void remote_connect(remote_t *r, uint32_t delay)
{
    post(delay, job_incoming, r, 0, NULL, 0);
}

/* L'appareil ferme un canal (ou s'éteint) */
static void remote_close(remote_t *r, chan_t *c)
{
    (void)r;
    if (c)
        post(2, job_closed, NULL, c->cid, NULL, 0);
}

static void job_acl_lost(void *a, uint32_t reason, const uint8_t *d, uint16_t n)
{
    (void)d, (void)n;
    uint8_t e[6] = {HCI_EVENT_DISCONNECTION_COMPLETE, 4, 0};
    little_endian_store_16(e, 3, remote_handle(a));
    e[5] = (uint8_t)reason;
    hci_emit(e, sizeof e);
}

static void remote_power_off(remote_t *r)
{
    remote_close(r, r->media);
    remote_close(r, r->ctl);
    remote_close(r, r->sig);
    post(3, job_acl_lost, r, ERROR_CODE_CONNECTION_TIMEOUT, NULL, 0);
    r->acl = false;
    r->ini = INI_NONE;
    r->absent = true;
}

/* ---------------------------------------------------------------- recherche SDP simulée */

static btstack_context_callback_registration_t *sdp_wait[8];
static int n_sdp_wait;
static bool sdp_busy;
static btstack_packet_handler_t sdp_cb;

static void job_sdp_next(void *a, uint32_t x, const uint8_t *d, uint16_t n)
{
    (void)a, (void)x, (void)d, (void)n;
    if (sdp_busy || !n_sdp_wait)
        return;
    btstack_context_callback_registration_t *r = sdp_wait[0];
    memmove(sdp_wait, sdp_wait + 1, (size_t)(--n_sdp_wait) * sizeof sdp_wait[0]);
    r->callback(r->context);
}

uint8_t sdp_client_register_query_callback(btstack_context_callback_registration_t *r)
{
    for (int i = 0; i < n_sdp_wait; i++)
        if (sdp_wait[i] == r)
            return ERROR_CODE_COMMAND_DISALLOWED;
    sdp_wait[n_sdp_wait++] = r;
    post(0, job_sdp_next, NULL, 0, NULL, 0);
    return 0;
}

static void sdp_attr(uint16_t id, const uint8_t *v)
{
    uint16_t len = (uint16_t)de_get_len(v);
    for (uint16_t i = 0; i < len; i++) {
        uint8_t e[11] = {SDP_EVENT_QUERY_ATTRIBUTE_VALUE, 9};
        little_endian_store_16(e, 2, 0);
        little_endian_store_16(e, 4, id);
        little_endian_store_16(e, 6, len);
        little_endian_store_16(e, 8, i);
        e[10] = v[i];
        sdp_cb(HCI_EVENT_PACKET, 0, e, sizeof e);
    }
}

static void job_sdp_answer(void *a, uint32_t uuid, const uint8_t *d, uint16_t n)
{
    (void)d, (void)n;
    remote_t *r = a;
    uint8_t status = !r || r->absent ? ERROR_CODE_PAGE_TIMEOUT : 0;
    if (!status) {
        r->acl = true;
        if (uuid == (r->is_phone ? BLUETOOTH_SERVICE_CLASS_AUDIO_SOURCE : BLUETOOTH_SERVICE_CLASS_AUDIO_SINK)) {
            uint8_t v[64], *s;
            de_create_sequence(v);
            de_add_number(v, DE_UUID, DE_SIZE_16, uuid);
            sdp_attr(BLUETOOTH_ATTRIBUTE_SERVICE_CLASS_ID_LIST, v);
            de_create_sequence(v);
            s = de_push_sequence(v);
            de_add_number(s, DE_UUID, DE_SIZE_16, BLUETOOTH_PROTOCOL_L2CAP);
            de_add_number(s, DE_UINT, DE_SIZE_16, BLUETOOTH_PSM_AVDTP);
            de_pop_sequence(v, s);
            s = de_push_sequence(v);
            de_add_number(s, DE_UUID, DE_SIZE_16, BLUETOOTH_PROTOCOL_AVDTP);
            de_add_number(s, DE_UINT, DE_SIZE_16, 0x0103);
            de_pop_sequence(v, s);
            sdp_attr(BLUETOOTH_ATTRIBUTE_PROTOCOL_DESCRIPTOR_LIST, v);
        }
        if (uuid == BLUETOOTH_PROTOCOL_AVCTP && r->avrcp != AV_NONE) {
            uint8_t v[64], *s;
            de_create_sequence(v);
            de_add_number(v, DE_UUID, DE_SIZE_16, BLUETOOTH_SERVICE_CLASS_AV_REMOTE_CONTROL_TARGET);
            sdp_attr(BLUETOOTH_ATTRIBUTE_SERVICE_CLASS_ID_LIST, v);
            de_create_sequence(v);
            s = de_push_sequence(v);
            de_add_number(s, DE_UUID, DE_SIZE_16, BLUETOOTH_PROTOCOL_L2CAP);
            de_add_number(s, DE_UINT, DE_SIZE_16, BLUETOOTH_PSM_AVCTP);
            de_pop_sequence(v, s);
            s = de_push_sequence(v);
            de_add_number(s, DE_UUID, DE_SIZE_16, BLUETOOTH_PROTOCOL_AVCTP);
            de_add_number(s, DE_UINT, DE_SIZE_16, 0x0104);
            de_pop_sequence(v, s);
            sdp_attr(BLUETOOTH_ATTRIBUTE_PROTOCOL_DESCRIPTOR_LIST, v);
        }
    }
    sdp_busy = false;
    uint8_t e[3] = {SDP_EVENT_QUERY_COMPLETE, 1, status};
    sdp_cb(HCI_EVENT_PACKET, 0, e, sizeof e);
    post(0, job_sdp_next, NULL, 0, NULL, 0);
}

uint8_t sdp_client_query_uuid16(btstack_packet_handler_t cb, bd_addr_t remote, uint16_t uuid)
{
    remote_t *r = remote_by_addr(remote);
    sdp_busy = true;
    sdp_cb = cb;
    uint32_t lag = r && uuid == BLUETOOTH_PROTOCOL_AVCTP && r->avrcp_lag ? r->avrcp_lag : 20;
    post(!r || r->absent ? 5120 : r->acl ? lag : r->page_ms, job_sdp_answer, r, uuid, NULL, 0);
    return 0;
}

/* ---------------------------------------------------------------- AVDTP parlé par les appareils */

static uint8_t CAPS[] = {0x01, 0x00, 0x07, 0x06, 0x00, 0x00, 0xFF, 0xFF, 0x02, 0x35};  /* (le dernier : bitpool maximal) */
/* transport du son, puis SBC 44,1 kHz stéréo conjointe, 16 blocs, 8 sous-bandes, bitpool 2 à 53 */
static const uint8_t CONF[] = {0x01, 0x00, 0x07, 0x06, 0x00, 0x00, 0x21, 0x15, 0x02, 0x35};

static void r_rsp(remote_t *r, uint8_t label, uint8_t type, uint8_t si, const uint8_t *p, int n)
{
    uint8_t m[64];
    m[0] = (uint8_t)(label << 4 | type);
    m[1] = si;
    if (n)
        memcpy(m + 2, p, (size_t)n);
    remote_send(r, r->sig, m, (uint16_t)(n + 2), r->rsp_lag);
}

static void job_r_timeout(void *a, uint32_t label, const uint8_t *d, uint16_t n)
{
    (void)d, (void)n;
    remote_t *r = a;
    if (!r->pending || r->label != label || !r->sig)
        return;
    r->pending = 0;
    r->unanswered++;
    if (verbose)
        printf("      %7u %s : pas de réponse à sa demande\n", (unsigned)now, r->name);
    if (r->hangup)
        remote_close(r, r->sig);
}

static void r_cmd(remote_t *r, uint8_t si, const uint8_t *p, int n, uint32_t delay)
{
    uint8_t m[64];
    r->label = (uint8_t)((r->label + 1) & 15);
    m[0] = (uint8_t)(r->label << 4 | CMD);
    m[1] = si;
    if (n)
        memcpy(m + 2, p, (size_t)n);
    r->pending = si;
    remote_send(r, r->sig, m, (uint16_t)(n + 2), delay);
    post((delay ? delay : r->lag) + 3000, job_r_timeout, r, r->label, NULL, 0);
}

static void r_setconf(remote_t *r, uint8_t acp, uint8_t ini)
{
    uint8_t p[2 + sizeof CONF] = {(uint8_t)(acp << 2), (uint8_t)(ini << 2)};
    memcpy(p + 2, CONF, sizeof CONF);
    r_cmd(r, SI_SETCONF, p, sizeof p, 0);
}

static void job_media_tick(void *a, uint32_t x, const uint8_t *d, uint16_t n)
{
    (void)x, (void)d, (void)n;
    remote_t *r = a;
    if (!r->streaming || !r->media || !r->send_media)
        return;
    uint8_t rtp[12 + 1 + 119] = {0x80, 0x60};
    rtp[12] = 1;
    post(0, job_to_local, NULL, r->media->cid, rtp, sizeof rtp);
    post(20, job_media_tick, r, 0, NULL, 0);
}

/* Ce que l'appareil entreprend de lui-même : à l'ouverture de la signalisation, puis à chaque réponse */
static void r_ini_step(remote_t *r, uint8_t type, const uint8_t *p, int n)
{
    uint8_t seid;
    if (r->ini == INI_NONE || r->ini_done || !r->sig)
        return;
    if (type == REJ || type == GREJ) {
        r->rejected++;
        r->rejected_si = r->step == 0 ? SI_DISCOVER : 0;
        r->reject_code = n ? p[n - 1] : 0;
    }
    switch (r->step) {
    case 0:     /* à l'ouverture : qu'avez-vous comme points de flux ? */
        r->step = 1;
        r_cmd(r, SI_DISCOVER, NULL, 0, r->first_lag);
        return;
    case 1:     /* la liste */
        if (type != ACC)
            break;
        r->n_our = 0;
        for (int i = 0; i + 1 < n && r->n_our < 8; i += 2) {
            r->our[r->n_our].seid = p[i] >> 2;
            r->our[r->n_our].in_use = p[i] >> 1 & 1;
            r->our[r->n_our].sink = p[i + 1] >> 3 & 1;
            r->n_our++;
        }
        r->probe_idx = -1;
        r->target = 0;
        if (r->ini != INI_PROBE) {
            /* le téléphone cherche un récepteur libre, l'enceinte qui se configure elle-même une source libre */
            for (int i = 0; i < r->n_our && !r->target; i++)
                if (r->our[i].sink == (r->ini == INI_PHONE) && !r->our[i].in_use)
                    r->target = r->our[i].seid;
            if (!r->target)
                break;
            r->step = 3;
            seid = (uint8_t)(r->target << 2);
            r_cmd(r, SI_GETCAP, &seid, 1, 0);
            return;
        }
        r->step = 2;
        /* fall through */
    case 2:     /* l'enceinte curieuse interroge nos points un à un, pris ou non */
        if (r->probe_idx >= 0 && type == REJ)
            r->rejected_si = SI_GETCAP;
        while (!r->no_caps && ++r->probe_idx < r->n_our)
            if (!r->probe_sinks_only || r->our[r->probe_idx].sink) {
                seid = (uint8_t)(r->our[r->probe_idx].seid << 2);
                r_cmd(r, SI_GETCAP, &seid, 1, 0);
                return;
            }
        if (!r->tws)
            break;
        /* … puis veut faire de nous sa jumelle : elle configure notre récepteur, pris ou non */
        for (int i = 0; i < r->n_our && !r->target; i++)
            if (r->our[i].sink)
                r->target = r->our[i].seid;
        if (!r->target)
            break;
        r->step = 4;
        r_setconf(r, r->target, 2);
        return;
    case 3:     /* capacités reçues : on configure */
        if (type != ACC)
            break;
        r->step = 4;
        r_setconf(r, r->target, 1);
        return;
    case 4:
        if (type != ACC) {
            r->rejected_si = SI_SETCONF;
            break;
        }
        r->we_are_configured = true;
        r->step = 5;
        seid = (uint8_t)(r->target << 2);
        r_cmd(r, SI_OPEN, &seid, 1, 0);
        return;
    case 5:
        if (type != ACC) {
            r->rejected_si = SI_OPEN;
            break;
        }
        r->step = 6;
        remote_connect(r, r->lag);      /* le canal du son */
        return;
    case 6:     /* canal du son ouvert */
        if (r->ini != INI_PHONE)
            break;                      /* l'enceinte attend que la source démarre */
        r->step = 7;
        seid = (uint8_t)(r->target << 2);
        r_cmd(r, SI_START, &seid, 1, 0);
        return;
    case 7:
        if (type != ACC) {
            r->rejected_si = SI_START;
            break;
        }
        r->streaming = true;
        post(5, job_media_tick, r, 0, NULL, 0);
        break;
    default:
        break;
    }
    r->ini_done = true;
}

/* Le téléphone met en pause puis relance (touches du lecteur) */
static void phone_suspend(remote_t *r)
{
    uint8_t seid = (uint8_t)(r->target << 2);
    r->streaming = false;
    r->step = 100;
    r->ini_done = false;
    r_cmd(r, SI_SUSPEND, &seid, 1, 1);
}

static void phone_start(remote_t *r)
{
    uint8_t seid = (uint8_t)(r->target << 2);
    r->step = 7;
    r->ini_done = false;
    r_cmd(r, SI_START, &seid, 1, 1);
}

/* La commande (AVRCP). Le poste ne demande à une enceinte que son volume : SetAbsoluteVolume. Elle le
 * prend au cran près, comme les vraies, et répond ce qu'elle a pris. Le reste est sans réponse. */
static void r_avrcp(remote_t *r, const uint8_t *d, uint16_t n)
{
    static const uint8_t SAV[] = {0x00, 0x48, 0x00, 0x00, 0x19, 0x58, 0x50, 0x00, 0x00, 0x01};
    if (n < 3 || (d[0] & 2) || d[1] != 0x11 || d[2] != 0x0E)
        return;
    if (n != 3 + sizeof SAV + 1 || memcmp(d + 3, SAV, sizeof SAV)) {
        if (n >= 10 && d[9] == 0x50)
            r->vol_cmds = -100;     /* demande de volume mal formée */
        return;
    }
    r->vol_cmds++;
    if (r->avrcp == AV_MUTE)
        return;
    uint8_t m[14];
    memcpy(m, d, 14);
    m[0] |= 2;                      /* réponse */
    if (r->avrcp == AV_OK)
        r->volume = d[13] / 8 * 8 + 7;
    m[3] = r->avrcp == AV_OK ? AVRCP_CTYPE_RESPONSE_ACCEPTED : AVRCP_CTYPE_RESPONSE_NOT_IMPLEMENTED;
    m[13] = (uint8_t)r->volume;
    remote_send(r, r->ctl, m, sizeof m, 0);
}

static void remote_on_channel(remote_t *r, chan_t *c)
{
    if (c->psm == BLUETOOTH_PSM_AVCTP) {
        r->ctl = c;
        return;
    }
    if (!r->sig && r->avrcp_opens)
        post(r->avrcp_opens, job_incoming, r, BLUETOOTH_PSM_AVCTP, NULL, 0);
    if (!r->sig) {
        r->sig = c;
        r->step = 0;
        r->ini_done = false;
        r->pending = 0;
        r->configured = r->opened = r->started = r->we_are_configured = r->streaming = false;
        r_ini_step(r, ACC, NULL, 0);
    } else if (!r->media) {
        r->media = c;
        if (c->incoming && r->step == 6)
            r_ini_step(r, ACC, NULL, 0);
    }
}

static void remote_on_closed(remote_t *r, chan_t *c)
{
    if (c == r->sig) {
        r->closed++;
        r->pending = 0;
        r->started = r->streaming = false;
    }
}

static void remote_rx(remote_t *r, chan_t *c, const uint8_t *d, uint16_t n)
{
    if (c == r->ctl) {
        r_avrcp(r, d, n);
        return;
    }
    if (c == r->media) {
        r->rx_media++;
        /* en-tête RTP (12 octets), nombre de trames sur 4 bits, puis ces trames, entières */
        /* (leur longueur dépend du débit : 119 octets, ou 83 quand la radio du module est partagée) */
        unsigned frames = n > 12 ? d[12] : 0, len = frames ? (n - 13u) / frames : 0;
        if (n < 13 || frames < 1 || frames > 15 || n != 13 + frames * len || (CAPS[9] == 0x35 && len != 119 && len != 83))
            r->bad_media++;
        r->media_frames += (int)frames;
        r->frame_len = (int)len;
        return;
    }
    if (c != r->sig || n < 2)
        return;
    uint8_t label = d[0] >> 4, type = d[0] & 3, si = d[1] & 0x3F;
    const uint8_t *p = d + 2;
    int len = n - 2;
    if (type != CMD) {
        if (!r->pending || label != r->label || si != r->pending) {
            r->stray++;     /* une réponse que personne ici n'attend : elle était pour un autre appareil */
            if (verbose)
                printf("      %7u %s : réponse inattendue (demande %u)\n", (unsigned)now, r->name, si);
            return;
        }
        r->pending = 0;
        r_ini_step(r, type, p, len);
        return;
    }
    switch (si) {
    case SI_DISCOVER: {
        uint8_t sep[2] = {(uint8_t)(1 << 2 | (r->sep_in_use ? 2 : 0)), (uint8_t)((r->is_phone ? 0 : 1) << 3)};
        r_rsp(r, label, ACC, si, sep, 2);
        break;
    }
    case SI_GETCAP:
    case SI_GETALLCAP:
        r_rsp(r, label, ACC, si, CAPS, sizeof CAPS);
        break;
    case SI_SETCONF:
        if (r->refuse_setconf) {
            uint8_t e[2] = {0x07, 0x29};
            r->setconf_refused++;
            r_rsp(r, label, REJ, si, e, 2);
        } else if (r->ini == INI_SELFCONF && r->step >= 1 && !r->ini_done) {
            /* elle est en train de nous configurer elle-même : pas deux configurations à la fois */
            uint8_t e[2] = {0x07, 0x31};
            r->setconf_refused++;
            r_rsp(r, label, REJ, si, e, 2);
        } else {
            r->configured = true;
            if (!r->is_phone && len >= 2)
                r->target = p[1] >> 2;
            r_rsp(r, label, ACC, si, NULL, 0);
        }
        break;
    case SI_OPEN:
        r->opened = true;
        r_rsp(r, label, ACC, si, NULL, 0);
        break;
    case SI_START:
        r->started = true;
        r_rsp(r, label, ACC, si, NULL, 0);
        break;
    case SI_SUSPEND:
        r->started = false;
        r_rsp(r, label, ACC, si, NULL, 0);
        break;
    case SI_CLOSE:
    case SI_ABORT:
    case SI_DELAY:
        r_rsp(r, label, ACC, si, NULL, 0);
        break;
    default:
        r_rsp(r, label, GREJ, si, NULL, 0);
        break;
    }
}

/* ---------------------------------------------------------------- scénarios */

static int fails;
#define CHECK(cond, ...) \
    do { \
        bool ok_ = (cond); \
        printf("    %s ", ok_ ? "bon  " : "ÉCHEC"); \
        printf(__VA_ARGS__); \
        printf("\n"); \
        fails += !ok_; \
    } while (0)

#define PHONE_ADDR "A4:50:46:11:22:33"
#define SPK_ADDR "F4:4E:FD:AA:BB:CC"

static void bt_on(void)
{
    bt_command("BT ON");
    run(200);
}

static remote_t *phone_arrives(bool playing)
{
    remote_t *p = remote_new("téléphone", PHONE_ADDR, true);
    p->ini = INI_PHONE;
    p->send_media = playing;
    remote_connect(p, 0);
    run(1500);
    return p;
}

/* Le téléphone est-il toujours servi : pause et lecture vues par la radio, son qui arrive au décodeur */
static void check_phone_alive(remote_t *p)
{
    int e0 = n_evs, d0 = sbc_decoded;
    phone_suspend(p);
    run(300);
    phone_start(p);
    run(600);
    CHECK(seen_from(e0, "SINK PAUSE") == 1 && seen_from(e0, "SINK PLAY") == 1,
          "le téléphone reste servi : sa pause et sa reprise arrivent à la radio (%d, %d)",
          seen_from(e0, "SINK PAUSE"), seen_from(e0, "SINK PLAY"));
    if (p->send_media)
        CHECK(sbc_decoded > d0 + 10, "le son du téléphone arrive toujours au décodeur (%d paquets)", sbc_decoded - d0);
    CHECK(p->stray == 0 && p->rejected == 0, "le téléphone n'a reçu ni réponse égarée ni refus (%d, %d)", p->stray, p->rejected);
}

static void check_streaming(remote_t *s, const char *what)
{
    int m0 = s->rx_media, f0 = s->media_frames;
    run(1000);
    CHECK(seen("SPK ON") >= 1 && s->started && s->rx_media - m0 > 30, "%s : enceinte reliée, le son part (%d paquets en 1 s)",
          what, s->rx_media - m0);
    /* 44 100 échantillons par seconde, 128 par trame : 344 trames */
    CHECK(s->bad_media == 0 && s->media_frames - f0 > 320 && s->media_frames - f0 < 370,
          "%s : paquets de son bien formés (%d mauvais), %d trames en 1 s pour 344 attendues", what, s->bad_media,
          s->media_frames - f0);
}

/* 1. Référence : l'enceinte seule */
static void sc_enceinte_seule(void)
{
    bt_on();
    remote_t *s = remote_new("enceinte", SPK_ADDR, false);
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
    run(3000);
    check_streaming(s, "seule");
    CHECK(cod_now == 0x240414, "le poste se présente de nouveau en haut-parleur");
    CHECK(role_switch_allowed && !role_requests, "sans téléphone, rien n'est changé aux rôles");
}

/* 2. Le cas demandé : téléphone d'abord, en lecture, puis une enceinte ordinaire */
static void sc_telephone_puis_enceinte(void)
{
    bt_on();
    remote_t *p = phone_arrives(true);
    CHECK(seen("SINK ON") == 1 && seen("SINK PLAY") == 1 && p->streaming, "téléphone relié et en lecture");
    remote_t *s = remote_new("enceinte", SPK_ADDR, false);
    bt_command("SCAN OFF");
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
    run(3000);
    check_streaming(s, "téléphone d'abord");
    CHECK(!role_switch_allowed && role_requests == 1,
          "rôles : maître demandé au téléphone, une fois (%d), et l'enceinte appelée ne peut pas le prendre", role_requests);
    check_phone_alive(p);
}

/* 3. Téléphone, puis une enceinte qui annonce son récepteur déjà pris (elle sert un autre appareil) */
static void sc_enceinte_prise(void)
{
    bt_on();
    remote_t *p = phone_arrives(true);
    remote_t *s = remote_new("enceinte prise", SPK_ADDR, false);
    s->sep_in_use = true;
    int e0 = n_evs;
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
    run(40000);
    CHECK(seen("SPK ON") == 0 && seen_from(e0, "SPK FAIL") == 1, "l'échec est annoncé à la radio (%s)", last("SPK FAIL"));
    CHECK(when_from(e0, "SPK FAIL") && when_from(e0, "SPK FAIL") - ev_at[e0] < 30000, "en moins de 30 s (%u s)",
          (unsigned)((when_from(e0, "SPK FAIL") - ev_at[e0]) / 1000));
    check_phone_alive(p);
}

/* 4. Téléphone, puis une enceinte curieuse : elle interroge tous nos points de flux, pris ou non */
static void sc_enceinte_curieuse(void)
{
    bt_on();
    remote_t *p = phone_arrives(true);
    remote_t *s = remote_new("enceinte curieuse", SPK_ADDR, false);
    s->ini = INI_PROBE;
    s->hangup = true;
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
    run(6000);
    CHECK(s->unanswered == 0, "l'enceinte a reçu réponse à toutes ses demandes (%d sans réponse)", s->unanswered);
    check_streaming(s, "enceinte curieuse");
    check_phone_alive(p);
}

/* 5. Téléphone, puis une enceinte qui cherche sa jumelle : elle veut configurer notre récepteur */
static void sc_enceinte_jumelle(void)
{
    bt_on();
    remote_t *p = phone_arrives(true);
    remote_t *s = remote_new("enceinte jumelle", SPK_ADDR, false);
    s->ini = INI_PROBE;
    s->probe_sinks_only = true;
    s->tws = true;
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
    run(6000);
    CHECK(s->rejected_si == SI_SETCONF && s->reject_code == 0x13,
          "sa configuration de notre récepteur est refusée : déjà pris (refus %u, code 0x%02x)", s->rejected_si, s->reject_code);
    check_streaming(s, "enceinte jumelle");
    check_phone_alive(p);
    /* elle s'éteint : le téléphone ne doit pas en pâtir */
    remote_power_off(s);
    run(500);
    check_phone_alive(p);
}

/* 5 bis. La même, plus brusque : elle configure notre récepteur sans rien demander d'abord, et avant
 * que le poste ait configuré le sien (elle tarde à lui répondre) ; puis elle s'en va */
static void sc_enceinte_jumelle_directe(void)
{
    bt_on();
    remote_t *p = phone_arrives(true);
    remote_t *s = remote_new("enceinte jumelle", SPK_ADDR, false);
    s->ini = INI_PROBE;
    s->tws = true;
    s->no_caps = true;
    s->first_lag = 5;
    s->rsp_lag = 60;
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
    run(6000);
    CHECK(s->rejected_si == SI_SETCONF && s->reject_code == 0x13,
          "sa configuration de notre récepteur est refusée : déjà pris (refus %u, code 0x%02x)", s->rejected_si, s->reject_code);
    check_phone_alive(p);
    remote_power_off(s);
    run(500);
    check_phone_alive(p);
}

/* 6. L'enceinte gardée se rallume et rappelle le poste d'elle-même, sans rien configurer */
static uint32_t revient_first_lag, revient_lag;     /* manies de l'enceinte qui revient, 0 : d'origine */

static void sc_enceinte_revient(bool with_phone, bool selfconf)
{
    sscanf_bd_addr(SPK_ADDR, nv.spk);
    nv.role = 1;
    snprintf(nv.name, sizeof nv.name, "Enceinte");
    remote_t *s = remote_new("enceinte", SPK_ADDR, false);
    s->absent = true;
    bt_on();
    remote_t *p = with_phone ? phone_arrives(true) : NULL;
    run(30000);     /* les trois essais annoncés échouent : elle est éteinte */
    CHECK(seen("SPK FAIL") == 1 && seen("SPK WAIT") >= 1, "éteinte : annoncée absente après trois essais");
    s->absent = false;
    s->ini = selfconf ? INI_SELFCONF : INI_NONE;
    if (revient_lag) {
        s->first_lag = revient_first_lag;
        s->lag = revient_lag;
    }
    int e0 = n_evs;
    remote_connect(s, 100);
    run(6000);
    check_streaming(s, selfconf ? "revenue d'elle-même, qui se configure" : "revenue d'elle-même");
    CHECK(seen_from(e0, "SPK FAIL") == 0 && s->closed == 0, "du premier coup, sans raccrocher");
    if (p)
        check_phone_alive(p);
}

static void sc_revient(void)
{
    sc_enceinte_revient(false, false);
}

static void sc_revient_tel(void)
{
    sc_enceinte_revient(true, false);
}

static void sc_revient_config(void)
{
    sc_enceinte_revient(true, true);
}

/* Elle se configure elle-même, mais tard : le poste, ne voyant rien venir, s'y est mis aussi.
 * Selon l'instant, elle a déjà fini, ou elle refuse la configuration du poste et mène la sienne. */
static void sc_revient_config_tard(void)
{
    revient_first_lag = 1400;
    revient_lag = 60;
    sc_enceinte_revient(true, true);
}

static void sc_revient_config_croisee(void)
{
    revient_first_lag = 1560;
    revient_lag = 60;
    sc_enceinte_revient(true, true);
}

/* 6 bis. Elle rappelle le poste alors que son récepteur est pris ailleurs : l'échec doit être dit */
static void sc_revient_prise(void)
{
    sscanf_bd_addr(SPK_ADDR, nv.spk);
    nv.role = 1;
    snprintf(nv.name, sizeof nv.name, "Enceinte");
    remote_t *s = remote_new("enceinte", SPK_ADDR, false);
    s->absent = true;
    bt_on();
    remote_t *p = phone_arrives(true);
    run(30000);
    s->absent = false;
    s->sep_in_use = true;
    int e0 = n_evs;
    remote_connect(s, 100);
    run(40000);
    CHECK(seen_from(e0, "SPK CONNECTING") >= 1 && seen_from(e0, "SPK FAIL 39") == 1 && seen_from(e0, "SPK WAIT") == 1,
          "connexion annoncée, puis l'échec et sa cause, puis « absente » (%s)", last("SPK FAIL"));
    CHECK(seen_from(e0, "SPK ON") == 0, "pas de « SPK ON »");
    check_phone_alive(p);
}

/* 6 ter. Téléphone et enceinte arrivent ensemble : la pile ne configure qu'un appareil à la fois */
static void sc_ensemble(void)
{
    sscanf_bd_addr(SPK_ADDR, nv.spk);
    nv.role = 1;
    snprintf(nv.name, sizeof nv.name, "Enceinte");
    remote_t *s = remote_new("enceinte", SPK_ADDR, false);
    s->absent = true;
    bt_on();
    run(30000);
    s->absent = false;
    remote_t *p = remote_new("téléphone", PHONE_ADDR, true);
    p->ini = INI_PHONE;
    p->send_media = true;
    p->first_lag = 150;     /* il tient la pile 150 ms : l'enceinte arrive pendant ce temps */
    remote_connect(p, 0);
    remote_connect(s, 20);
    run(5000);
    CHECK(seen("SINK ON") == 1 && p->streaming, "téléphone relié, en lecture");
    check_streaming(s, "arrivée en même temps que le téléphone");
    check_phone_alive(p);
}

/* 6 quinquies. Enceinte gardée, absente, pendant que le téléphone joue : le modem ne la rappelle pas
 * de lui-même (l'appel hacherait le son du téléphone) ; la touche « Réessayer » de la radio, si */
static void sc_reessayer(void)
{
    sscanf_bd_addr(SPK_ADDR, nv.spk);
    nv.role = 1;
    snprintf(nv.name, sizeof nv.name, "Enceinte au nom bien long");
    remote_t *s = remote_new("enceinte", SPK_ADDR, false);
    s->absent = true;
    bt_on();
    remote_t *p = phone_arrives(true);
    run(30000);
    CHECK(seen("SPK FAIL 04") == 1 && seen("SPK WAIT") >= 1, "éteinte : annoncée absente, avec la cause (%s)", last("SPK FAIL"));
    /* « Réessayer » alors qu'elle est toujours éteinte : elle reste gardée */
    int e0 = n_evs;
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte au nom b");
    run(30000);
    CHECK(seen_from(e0, "SPK FAIL 04") == 1 && seen_from(e0, "SPK WAIT") == 1 && nv.role == 1,
          "redemandée, toujours éteinte : de nouveau « absente », et toujours gardée");
    /* elle est rallumée, mais ne rappelle pas le poste : rien ne se passe tant que le téléphone joue */
    s->absent = false;
    e0 = n_evs;
    run(150000);
    CHECK(seen_from(e0, "SPK CONNECTING") == 0, "rallumée, téléphone en lecture : le modem ne l'appelle pas de lui-même");
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte au nom b");
    run(3000);
    check_streaming(s, "redemandée par la radio");
    CHECK(!strcmp(last("SPK NAME"), "SPK NAME Enceinte au nom bien long"), "sous son nom entier (%s)", last("SPK NAME"));
    check_phone_alive(p);
}

/* 6 quater. Le téléphone s'en va : l'enceinte continue de recevoir la radio */
static void sc_telephone_part(void)
{
    bt_on();
    remote_t *p = phone_arrives(true);
    remote_t *s = remote_new("enceinte", SPK_ADDR, false);
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
    run(3000);
    remote_power_off(p);
    run(1000);
    CHECK(seen("SINK OFF") >= 2, "départ du téléphone annoncé");
    check_streaming(s, "téléphone parti");
    /* puis l'enceinte est oubliée par l'utilisateur */
    bt_command("SPK OFF");
    run(500);
    CHECK(s->closed == 1 && nv.role == 0, "« SPK OFF » : enceinte lâchée et oubliée");
}

/* 7. Une enceinte qui refuse notre configuration : l'échec doit venir vite, avec sa cause */
static void sc_enceinte_refuse(void)
{
    bt_on();
    remote_t *p = phone_arrives(false);
    remote_t *s = remote_new("enceinte qui refuse", SPK_ADDR, false);
    s->refuse_setconf = true;
    int e0 = n_evs;
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
    run(60000);
    CHECK(seen_from(e0, "SPK FAIL") == 1, "l'échec est annoncé (%s)", last("SPK FAIL"));
    CHECK(when_from(e0, "SPK FAIL") && when_from(e0, "SPK FAIL") - ev_at[e0] < 30000, "en moins de 30 s (%u s)",
          (unsigned)((when_from(e0, "SPK FAIL") - ev_at[e0]) / 1000));
    CHECK(s->setconf_refused == 3, "trois essais (%d)", s->setconf_refused);
    check_phone_alive(p);
}

/* 8. Un téléphone lent (plus de 200 ms entre ses demandes), puis l'enceinte */
static void sc_telephone_lent(void)
{
    bt_on();
    remote_t *p = remote_new("téléphone lent", PHONE_ADDR, true);
    p->ini = INI_PHONE;
    p->send_media = true;
    p->first_lag = 350;
    p->lag = 320;
    remote_connect(p, 0);
    run(6000);
    CHECK(seen("SINK ON") == 1 && p->streaming, "téléphone lent relié, en lecture (étape %d, refus %d)", p->step, p->rejected);
    p->lag = 4;
    remote_t *s = remote_new("enceinte", SPK_ADDR, false);
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
    run(4000);
    check_streaming(s, "après un téléphone lent");
}

/* 9. L'autre ordre : enceinte d'abord, puis le téléphone */
static void sc_enceinte_puis_telephone(void)
{
    bt_on();
    remote_t *s = remote_new("enceinte", SPK_ADDR, false);
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
    run(3000);
    int m0 = s->rx_media;
    remote_t *p = phone_arrives(true);
    CHECK(seen("SINK ON") == 1 && seen("SINK PLAY") == 1, "téléphone relié et en lecture, enceinte déjà là");
    /* le son vers l'enceinte se tait pendant que le téléphone se relie (une seconde après qu'il l'est) : en
     * une seconde et demie, bien moins que les 75 paquets d'un flux continu */
    CHECK(s->rx_media - m0 < 40, "le son vers l'enceinte a laissé la place au téléphone qui se reliait (%d paquets en 1,5 s)",
          s->rx_media - m0);
    check_streaming(s, "enceinte d'abord");
    check_phone_alive(p);
}

/* Événements du contrôleur pour un téléphone qui appelle sans que la suite arrive */
#define TEL_ADDR_OCTETS {0x11, 0x22, 0x33, 0x44, 0x55, 0x66}
static void emit_request(uint32_t cod)
{
    const bd_addr_t a = TEL_ADDR_OCTETS;
    uint8_t e[12] = {HCI_EVENT_CONNECTION_REQUEST, 10};
    reverse_bd_addr(a, &e[2]);
    little_endian_store_24(e, 8, cod);
    e[11] = 1;
    hci_emit(e, sizeof e);
}

static void emit_complete(uint8_t status, uint16_t handle)
{
    const bd_addr_t a = TEL_ADDR_OCTETS;
    uint8_t e[13] = {HCI_EVENT_CONNECTION_COMPLETE, 11, status};
    little_endian_store_16(e, 3, handle);
    reverse_bd_addr(a, &e[5]);
    e[11] = 1;
    hci_emit(e, sizeof e);
}

static void emit_disconnect(uint16_t handle, uint8_t reason)
{
    uint8_t e[6] = {HCI_EVENT_DISCONNECTION_COMPLETE, 4, 0};
    little_endian_store_16(e, 3, handle);
    e[5] = reason;
    hci_emit(e, sizeof e);
}

static int media_in(remote_t *s, uint32_t ms)
{
    int m0 = s->rx_media;
    run(ms);
    return s->rx_media - m0;
}

/* 9 bis. L'enceinte joue, un téléphone appelle et l'appairage traîne, ou n'aboutit pas : le son vers
 * l'enceinte lui laisse la place, douze secondes au plus, puis reprend dans tous les cas */
static void sc_telephone_qui_traine(void)
{
    bt_on();
    remote_t *s = remote_new("enceinte", SPK_ADDR, false);
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
    run(3000);
    check_streaming(s, "avant l'appel");
    /* l'appel, puis plus rien : appairage laissé en plan sur le téléphone */
    emit_request(0x5A020C);
    run(100);
    int quiet = media_in(s, 5000);
    CHECK(quiet <= 2, "un téléphone appelle : le son vers l'enceinte est suspendu (%d paquets en 5 s)", quiet);
    run(7500);
    check_streaming(s, "douze secondes plus tard, téléphone jamais relié");
    /* l'appel, puis la liaison manquée : le son reprend aussitôt */
    emit_request(0x5A020C);
    run(300);
    emit_complete(0x04, 0);
    run(100);
    check_streaming(s, "liaison avec le téléphone manquée");
    /* l'appel, la liaison, puis le téléphone repart (appairage refusé) : de même */
    emit_request(0x5A020C);
    run(200);
    emit_complete(0, 0x0055);
    quiet = media_in(s, 2000);
    CHECK(quiet <= 2, "liaison établie, appairage en cours : toujours suspendu (%d paquets en 2 s)", quiet);
    emit_disconnect(0x0077, 0x13);          /* une autre liaison qui tombe : sans effet */
    quiet = media_in(s, 500);
    CHECK(quiet <= 2, "la fin d'une autre liaison ne fait pas reprendre le son (%d paquets)", quiet);
    emit_disconnect(0x0055, 0x05);
    run(100);
    check_streaming(s, "téléphone reparti avant d'être relié");
    /* un appareil audio qui appelle (une enceinte qu'on a quittée) : ce n'est pas un téléphone, rien n'est suspendu */
    emit_request(0x240414);
    check_streaming(s, "appel d'un appareil audio");
    CHECK(s->bad_media == 0, "aucun paquet de son mal formé à la reprise (%d)", s->bad_media);
}

/* 10. Enceinte occupée (refus faute de place), téléphone relié : « occupée », et le téléphone reste */
static void sc_enceinte_occupee(void)
{
    bt_on();
    remote_t *p = phone_arrives(true);
    remote_t *s = remote_new("enceinte occupée", SPK_ADDR, false);
    s->l2cap_busy = true;
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
    run(30000);
    CHECK(seen("SPK FAIL BUSY") == 1, "annoncée occupée (%s)", last("SPK FAIL"));
    check_phone_alive(p);
}

/* 11. Enceinte éteinte, téléphone relié : l'échec porte sa cause */
static void sc_enceinte_eteinte(void)
{
    bt_on();
    remote_t *p = phone_arrives(true);
    remote_t *s = remote_new("enceinte éteinte", SPK_ADDR, false);
    s->absent = true;
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
    run(40000);
    CHECK(seen("SPK FAIL") == 1, "l'échec est annoncé (%s)", last("SPK FAIL"));
    check_phone_alive(p);
}

/* 12. L'enceinte reliée s'éteint pendant que le téléphone joue, puis revient */
static void sc_enceinte_perdue(void)
{
    bt_on();
    remote_t *p = phone_arrives(true);
    remote_t *s = remote_new("enceinte", SPK_ADDR, false);
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
    run(3000);
    check_streaming(s, "avant");
    remote_power_off(s);
    run(40000);
    CHECK(seen("SPK LOST") == 1 && seen("SPK WAIT") >= 1, "perdue, puis annoncée absente");
    check_phone_alive(p);
    s->absent = false;
    remote_connect(s, 100);
    run(4000);
    int on = seen("SPK ON");
    check_streaming(s, "revenue");
    CHECK(on == 2, "« SPK ON » redit à la radio (%d)", on);
}

/* 13. Volume propre de l'enceinte : le poste le met au maximum, une fois par liaison, et le dit à la radio */
static remote_t *vol_spk(av_t av, uint32_t opens)
{
    remote_t *s = remote_new("enceinte", SPK_ADDR, false);
    s->avrcp = av;
    s->avrcp_opens = opens;
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
    run(6000);
    return s;
}

static void sc_volume(void)
{
    bt_on();
    CHECK(bt_speaker_volume() == BT_SPK_VOL_UNKNOWN, "sans enceinte : volume inconnu");
    remote_t *s = vol_spk(AV_OK, 0);
    CHECK(s->vol_cmds == 1 && s->volume == 127, "demandé une fois, au maximum (%d demande(s), volume %d)", s->vol_cmds, s->volume);
    CHECK(seen("SPK VOL 127") >= 1 && bt_speaker_volume() == 127, "dit à la radio (%s)", last("SPK VOL"));
    check_streaming(s, "pendant ce temps");
    /* l'utilisateur la baisse : le poste ne le contrarie pas */
    s->volume = 20;
    run(60000);
    CHECK(s->vol_cmds == 1 && s->volume == 20, "baissée depuis l'enceinte : elle le reste (%d)", s->volume);
    CHECK(seen("SPK VOL 127") == 3, "dit trois fois à la radio, pas davantage (%d)", seen("SPK VOL 127"));
    /* la radio redémarre, et redemande où en est le module : le volume est redit */
    int e0 = n_evs;
    bt_command("MODE");
    run(200);
    CHECK(seen_from(e0, "SPK ON") == 1 && seen_from(e0, "SPK VOL 127") == 1, "redit avec l'état de l'enceinte");
    /* lâchée : la commande aussi, sinon la liaison radio resterait tenue */
    bt_command("SPK OFF");
    run(500);
    CHECK(!s->sig && !s->ctl && bt_speaker_volume() == BT_SPK_VOL_UNKNOWN, "« SPK OFF » : signalisation et commande fermées");
    e0 = n_evs;
    run(20000);
    CHECK(!seen_from(e0, "SPK VOL"), "lâchée : plus rien n'est redit");
    /* reprise : redemandé, la liaison est neuve */
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
    run(6000);
    CHECK(s->vol_cmds == 2 && s->volume == 127 && seen_from(e0, "SPK VOL 127") >= 1, "reliée de nouveau : redemandé (%d)", s->vol_cmds);
}

static void sc_volume_ouverte(void)
{
    /* l'enceinte ouvre elle-même la commande : aussitôt (avant le flux), après lui, ou en même temps que le poste */
    static const uint32_t when[] = {1, 40, 900, 1480, 1520, 1530, 1560, 3000};
    for (unsigned i = 0; i < sizeof when / sizeof when[0]; i++) {
        fflush(stdout);
        pid_t pid = fork();
        if (!pid) {
            fails = 0;
            bt_on();
            remote_t *s = vol_spk(AV_OK, when[i]);
            CHECK(s->vol_cmds == 1 && s->volume == 127 && seen("SPK VOL 127") >= 1,
                  "ouverte par elle après %u ms : réglée une fois (%d demande(s), volume %d)", (unsigned)when[i], s->vol_cmds, s->volume);
            check_streaming(s, "pendant ce temps");
            bt_command("SPK OFF");
            run(1000);
            CHECK(!s->sig && !s->ctl, "lâchée : plus rien d'ouvert");
            fflush(stdout);
            _exit(fails != 0);
        }
        int st = 0;
        waitpid(pid, &st, 0);
        CHECK(WIFEXITED(st) && !WEXITSTATUS(st), "commande ouverte après %u ms", (unsigned)when[i]);
    }
}

static void check_no_volume(remote_t *s, int cmds, const char *what)
{
    CHECK(s->vol_cmds == cmds && bt_speaker_volume() == BT_SPK_VOL_REFUSED && !seen("SPK VOL"),
          "%s : rien n'est annoncé à la radio (%d demande(s))", what, s->vol_cmds);
    check_streaming(s, what);
    run(60000);
    CHECK(s->vol_cmds == cmds && s->closed == 0, "%s : et le poste n'insiste pas", what);
}

static void sc_volume_refuse(void)
{
    bt_on();
    check_no_volume(vol_spk(AV_REFUSE, 0), 1, "volume refusé");
}

static void sc_volume_muette(void)
{
    bt_on();
    check_no_volume(vol_spk(AV_MUTE, 0), 1, "demande sans réponse");
}

static void sc_volume_absent(void)
{
    bt_on();
    check_no_volume(vol_spk(AV_NONE, 0), 0, "enceinte sans commande");
}

/* Avec un téléphone relié et sa propre commande : chacun la sienne */
static void sc_volume_tel(void)
{
    bt_on();
    remote_t *p = remote_new("téléphone", PHONE_ADDR, true);
    p->ini = INI_PHONE;
    p->send_media = true;
    p->avrcp = AV_OK;
    p->volume = 33;
    remote_connect(p, 0);
    run(4000);
    CHECK(p->ctl != NULL, "commande ouverte avec le téléphone");
    remote_t *s = vol_spk(AV_OK, 0);
    CHECK(s->vol_cmds == 1 && s->volume == 127 && seen("SPK VOL 127") >= 1, "enceinte au maximum");
    CHECK(p->vol_cmds == 0 && p->volume == 33, "le volume du téléphone n'est pas touché");
    check_streaming(s, "avec un téléphone");
    bt_command("SPK OFF");
    run(500);
    CHECK(!s->ctl && p->ctl, "enceinte lâchée : la commande du téléphone reste");
    check_phone_alive(p);
}

/* L'enceinte est lâchée, ou s'éteint, pendant que sa commande s'ouvre : rien ne doit rester ouvert */
static void sc_volume_interrompu(void)
{
    for (int how = 0; how < 3; how++) {
        fflush(stdout);
        pid_t pid = fork();
        if (!pid) {
            fails = 0;
            bt_on();
            remote_t *s = remote_new("enceinte", SPK_ADDR, false);
            s->avrcp = AV_OK;
            s->avrcp_lag = 700;
            bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
            for (int i = 0; i < 400 && !seen("SPK ON"); i++)
                run(10);
            run(1800);              /* la recherche de sa commande est en cours */
            CHECK(s->started && !s->ctl && !s->vol_cmds, "flux parti, commande en train de s'ouvrir");
            if (how == 0) {
                bt_command("SPK OFF");
                run(3000);
                CHECK(!s->sig && !s->ctl && !s->vol_cmds && !seen("SPK VOL"), "lâchée : la commande ouverte trop tard est refermée");
            } else if (how == 1) {
                remote_power_off(s);
                run(30000);
                s->absent = false;
                s->avrcp_lag = 0;
                remote_connect(s, 10);
                run(8000);
                CHECK(s->vol_cmds == 1 && s->volume == 127, "éteinte puis revenue : réglée (%d)", s->vol_cmds);
                check_streaming(s, "revenue");
            } else {
                /* l'utilisateur en choisit une autre : c'est elle qui est réglée */
                remote_t *o = remote_new("autre enceinte", "F4:4E:FD:11:22:33", false);
                o->avrcp = AV_OK;
                bt_command("SPK CONNECT F4:4E:FD:11:22:33 Autre");
                run(8000);
                CHECK(o->vol_cmds == 1 && o->volume == 127 && !s->vol_cmds, "l'autre est réglée, pas la première (%d, %d)",
                      o->vol_cmds, s->vol_cmds);
                CHECK(!s->ctl && !s->sig, "plus rien d'ouvert avec la première");
                check_streaming(o, "l'autre enceinte");
            }
            fflush(stdout);
            _exit(fails != 0);
        }
        int st = 0;
        waitpid(pid, &st, 0);
        CHECK(WIFEXITED(st) && !WEXITSTATUS(st), "cas %d", how);
    }
}

/* Débit du son vers l'enceinte : le plus haut quand elle est seule sur la radio du module, « qualité moyenne »
 * dès qu'un téléphone joue ou que le Wi-Fi est allumé, et retour ; toujours des paquets bien formés */
static void sc_debit(void)
{
    bt_on();
    remote_t *s = remote_new("enceinte", SPK_ADDR, false);
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
    run(4000);
    CHECK(s->frame_len == 119 && enc_configs == 1, "enceinte seule : le débit le plus haut (trames de %d octets)", s->frame_len);
    remote_t *p = phone_arrives(true);
    run(4000);
    CHECK(s->frame_len == 83, "un téléphone joue : débit réduit (trames de %d octets)", s->frame_len);
    check_streaming(s, "débit réduit");
    phone_suspend(p);
    run(3000);
    CHECK(s->frame_len == 119, "il se tait : débit rétabli (%d)", s->frame_len);
    phone_start(p);
    run(3000);
    CHECK(s->frame_len == 83, "il reprend : débit réduit (%d)", s->frame_len);
    phone_suspend(p);
    run(3000);
    bt_radio_shared(true);
    run(3000);
    CHECK(s->frame_len == 83, "Wi-Fi allumé : débit réduit (%d)", s->frame_len);
    check_streaming(s, "avec le Wi-Fi");
    bt_radio_shared(false);
    run(3000);
    CHECK(s->frame_len == 119, "Wi-Fi éteint : débit rétabli (%d)", s->frame_len);
    CHECK(s->bad_media == 0 && enc_configs == 7, "aucun paquet mal formé d'un débit à l'autre (%d), six changements (%d)",
          s->bad_media, enc_configs - 1);
}

/* Durée dite par le dernier « MIC REFAIRE », 0 s'il n'y en a pas */
static unsigned redo_ms(void)
{
    for (int i = n_evs - 1; i >= 0; i--)
        if (!strncmp(evs[i], "MIC REFAIRE ", 12))
            return (unsigned)strtoul(evs[i] + 12, NULL, 10);
    return 0;
}

static uint32_t redo_at(void)
{
    for (int i = n_evs - 1; i >= 0; i--)
        if (!strncmp(evs[i], "MIC REFAIRE", 11))
            return ev_at[i];
    return 0;
}

/* Son vers l'enceinte interrompu : la radio est prévenue, pour mesurer de nouveau le retard de l'enceinte */
static remote_t *spk_plays(void)
{
    bt_on();
    remote_t *s = remote_new("enceinte", SPK_ADDR, false);
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
    run(8000);
    return s;
}

static void sc_son_interrompu(void)
{
    remote_t *s = spk_plays();
    CHECK(seen("SPK ON") == 1 && seen("MIC REFAIRE") == 0, "rien tant que le son part bien");
    CHECK(ctrl_in_max <= 2, "en temps ordinaire le contrôleur ne garde presque rien (%d paquets au plus)", ctrl_in_max);
    /* un trou court : l'avance d'une enceinte y suffit */
    air_hold(60);
    run(3000);
    CHECK(seen("MIC REFAIRE") == 0, "plus rien ne passe pendant 60 ms : l'avance de l'enceinte y suffit, rien n'est dit");
    /* Le trou que le contrôleur encaisse seul : il garde huit paquets, 162 ms de son, et la pile n'attend son
     * tour que le reste du temps. Aucun paquet n'attend 150 ms, et l'enceinte reste 200 ms sans rien recevoir. */
    spk_rx_gap = 0;
    ctrl_in_max = 0;
    air_hold(200);
    uint32_t t0 = now;
    run(3000);
    CHECK(spk_rx_gap >= 200 && ctrl_in_max == ctrl_slots, "plus rien ne passe pendant 200 ms : l'enceinte reste %u ms sans son, le contrôleur a gardé %d paquets",
          (unsigned)spk_rx_gap, ctrl_in_max);
    CHECK(seen("MIC REFAIRE") == 1, "… et c'est dit à la radio, une fois (%d)", seen("MIC REFAIRE"));
    CHECK(redo_ms() >= 170 && redo_ms() <= 240, "… avec le retard que le son a pris au-dessus de l'ordinaire (%u ms pour 180 à 230)", redo_ms());
    CHECK(redo_at() >= t0 + 1200 && redo_at() < t0 + 1700, "… une fois le son revenu à l'heure depuis une seconde (%u ms après le début du trou)",
          (unsigned)(redo_at() - t0));
    check_streaming(s, "après le trou");
    /* Les attentes courtes qui s'ajoutent : chaque paquet attend 100 ms son tour, aucun 150 ms, et en 400 ms
     * l'enceinte n'a reçu que quatre paquets, 81 ms de son */
    run(2000);
    int n0 = seen("MIC REFAIRE");
    ref_frames = &s->media_frames;
    ref_frames0 = s->media_frames;
    ref_at = now;
    cansend_delay = 100;
    run(400);
    cansend_delay = 0;
    run(3000);
    CHECK(seen("MIC REFAIRE") == n0 + 1, "chaque paquet retenu 100 ms, pendant 400 ms : dit une fois (%d)", seen("MIC REFAIRE") - n0);
    CHECK(redo_ms() >= 260 && redo_ms() <= 400, "… avec le retard que le son a pris (%u ms)", redo_ms());
    /* (à 20 ms près : le repère tombe n'importe où entre deux paquets) */
    CHECK(redo_behind <= 85, "… une fois ce retard rattrapé : il manque alors %d ms de son à l'enceinte, pas plus que d'ordinaire", redo_behind);
    ref_frames = NULL;
    /* Un trou qui dure : redit toutes les deux secondes (la radio attend cinq secondes de calme pour mesurer),
     * et une dernière fois quand le son est revenu à l'heure */
    run(2000);
    n0 = seen("MIC REFAIRE");
    air_hold(5000);
    t0 = now;
    run(5000);
    CHECK(seen("MIC REFAIRE") - n0 == 2, "plus rien ne passe pendant 5 s : dit deux fois pendant le trou (%d)", seen("MIC REFAIRE") - n0);
    run(4000);
    CHECK(seen("MIC REFAIRE") - n0 == 3, "… et une fois à la fin (%d)", seen("MIC REFAIRE") - n0);
    CHECK(redo_at() >= t0 + 5000 && redo_at() < t0 + 7500, "… le son revenu à l'heure (%u ms après le début)", (unsigned)(redo_at() - t0));
    check_streaming(s, "après le long trou");
    /* (cinq retards dits en trente secondes : la liaison passe pour agitée, et seuls de plus grands retards
     * seraient dits. Une minute de calme, et le seuil est revenu.) */
    run(60000);
    /* des trous qui se suivent de près : un message au plus par deux secondes */
    n0 = seen("MIC REFAIRE");
    t0 = now;
    for (int i = 0; i < 6; i++) {
        air_hold(200);
        run(700);
    }
    run(3000);
    int n = seen("MIC REFAIRE") - n0;
    CHECK(n >= 2 && n <= 3, "six trous de 200 ms en 4,2 s : dit %d fois, pas plus d'une par deux secondes", n);
    CHECK(redo_at() >= t0 + 3700, "… dont une après le dernier (%u ms après le début)", (unsigned)(redo_at() - t0));
    run(10000);
    CHECK(seen("MIC REFAIRE") - n0 == n, "puis plus rien tant que le son part bien");
    /* un téléphone se relie : le son vers l'enceinte lui laisse la place, puis reprend */
    n0 = seen("MIC REFAIRE");
    phone_arrives(true);
    run(3000);
    CHECK(seen("MIC REFAIRE") - n0 == 1, "suspendu le temps qu'un téléphone se relie : dit à la reprise (%d)", seen("MIC REFAIRE") - n0);
    CHECK(redo_ms() >= 900 && redo_ms() <= 13000, "… avec la durée de la suspension (%u ms)", redo_ms());
    /* juste après la connexion de l'enceinte, la radio mesure d'elle-même : rien à lui dire */
    bt_command("SPK OFF");
    run(3000);
    int e0 = n_evs;
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
    run(2500);
    air_hold(400);
    run(1900);
    CHECK(seen_from(e0, "SPK ON") == 1 && seen_from(e0, "MIC REFAIRE") == 0, "dans les cinq secondes qui suivent la connexion : rien");
    run(6000);
    CHECK(seen_from(e0, "MIC REFAIRE") == 0, "… ni ensuite : le trou est passé");
}

/* Le retard se juge au-dessus de l'ordinaire : un contrôleur qui garde longtemps chaque paquet (radio du module
 * partagée) ne fait ni crier sans cesse, ni taire un vrai trou */
static void sc_trou_garde(void)
{
    ctrl_slots = 20;
    air_ms = 80;
    remote_t *s = spk_plays();
    run(20000);
    CHECK(seen("SPK ON") == 1 && seen("MIC REFAIRE") == 0, "le contrôleur garde chaque paquet 80 ms : rien en temps ordinaire");
    check_streaming(s, "garde de 80 ms");
    uint32_t t0 = now;
    air_hold(300);
    run(4000);
    CHECK(seen("MIC REFAIRE") == 1, "… plus rien ne passe pendant 300 ms : dit une fois (%d)", seen("MIC REFAIRE"));
    CHECK(redo_ms() >= 180 && redo_ms() <= 320, "… avec le retard pris au-dessus de l'ordinaire (%u ms)", redo_ms());
    CHECK(redo_at() >= t0 + 300 && redo_at() < t0 + 1500, "… une fois le son revenu à l'ordinaire (%u ms après le début du trou)",
          (unsigned)(redo_at() - t0));
    run(30000);
    CHECK(seen("MIC REFAIRE") == 1, "… et ce n'est pas redit ensuite (%d en 30 s)", seen("MIC REFAIRE") - 1);
    /* la garde monte d'un coup et reste (le Wi-Fi s'allume) : dit une fois, quand le retard s'est posé, et
     * c'est l'ordinaire ensuite */
    int n0 = seen("MIC REFAIRE");
    t0 = now;
    air_ms = 260;
    run(30000);
    int n = seen("MIC REFAIRE") - n0;
    CHECK(n == 1 && redo_at() >= t0 + 2000 && redo_at() < t0 + 3000, "la garde passe d'un coup de 80 à 260 ms et y reste : dit %d fois, %u ms après",
          n, (unsigned)(redo_at() - t0));
    CHECK(redo_ms() >= 150 && redo_ms() <= 230, "… avec le retard pris (%u ms pour 180)", redo_ms());
    n0 = seen("MIC REFAIRE");
    run(30000);
    CHECK(seen("MIC REFAIRE") == n0, "… puis plus rien (%d en 30 s)", seen("MIC REFAIRE") - n0);
    t0 = now;
    air_hold(400);
    run(4000);
    CHECK(seen("MIC REFAIRE") == n0 + 1 && redo_at() >= t0 + 400, "… et un trou de 400 ms est encore dit, une fois (%d)", seen("MIC REFAIRE") - n0);
    /* la garde retombe (le Wi-Fi s'éteint) : le retard qui s'était installé cesse, c'est dit aussi */
    run(20000);
    n0 = seen("MIC REFAIRE");
    t0 = now;
    air_ms = 20;
    run(20000);
    CHECK(seen("MIC REFAIRE") == n0 + 1 && redo_at() >= t0 + 2500 && redo_at() < t0 + 6000, "la garde retombe à 20 ms : dit une fois (%d), %u ms après",
          seen("MIC REFAIRE") - n0, (unsigned)(redo_at() - t0));
    CHECK(redo_ms() >= 200 && redo_ms() <= 280, "… avec le retard retombé (%u ms pour 240)", redo_ms());
    run(40000);
    /* un retard qui s'installe quatre secondes puis cesse : dit quand il s'est posé, et quand il a cessé */
    n0 = seen("MIC REFAIRE");
    t0 = now;
    air_ms = 270;
    run(4000);
    air_ms = 20;
    run(8000);
    n = seen("MIC REFAIRE") - n0;
    CHECK(n == 2 && redo_at() >= t0 + 4000, "250 ms de retard pendant quatre secondes : dit %d fois, la dernière %u ms après le début",
          n, (unsigned)(redo_at() - t0));
    /* des retards dits de loin en loin ne font pas une liaison agitée : après le cinquième de ce scénario, deux
     * trous à huit secondes d'écart sont dits comme les premiers */
    run(40000);
    for (int k = 0; k < 3; k++) {
        n0 = seen("MIC REFAIRE");
        air_hold(250);
        run(8000);
        CHECK(seen("MIC REFAIRE") == n0 + 1, "un trou de 250 ms, %s : dit (%d)", k ? "huit secondes après le précédent" : "quarante secondes après le précédent",
              seen("MIC REFAIRE") - n0);
    }
    /* une garde longue dès la connexion : rien */
    for (int how = 0; how < 2; how++) {
        fflush(stdout);
        pid_t pid = fork();
        if (!pid) {
            fails = 0;
            n_evs = 0;
            air_ms = how ? 180 : 130;
            bt_command("SPK OFF");
            run(3000);
            int e0 = n_evs;
            bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
            run(60000);
            CHECK(seen_from(e0, "SPK ON") == 1 && seen_from(e0, "MIC REFAIRE") == 0, "garde de %u ms dès la connexion : rien en une minute (%d)",
                  (unsigned)air_ms, seen_from(e0, "MIC REFAIRE"));
            fflush(stdout);
            _exit(fails ? 1 : 0);
        }
        int st = 0;
        waitpid(pid, &st, 0);
        fails += !(WIFEXITED(st) && !WEXITSTATUS(st));
    }
}

/* Liaison irrégulière : la radio du module est prise ailleurs 80 ms toutes les 200 ms (le Wi-Fi), ou garde chaque
 * paquet un temps au hasard. Le retard ne retombe jamais tout en bas : un trou y est dit une fois, pas toutes
 * les deux secondes sans fin (relecture du 01/01/2027 : 60 messages en deux minutes, et la radio, qui attend
 * cinq secondes de calme, ne mesurait plus). */
static void sc_trou_agitee(void)
{
    static const struct {
        uint32_t every, busy, jitter;
        const char *what;
    } cases[] = {{200, 80, 0, "radio prise ailleurs 80 ms toutes les 200 ms"},
                 {300, 100, 0, "radio prise ailleurs 100 ms toutes les 300 ms"},
                 {0, 0, 80, "paquets gardés 20 ms plus 0 à 80 au hasard"}};
    for (unsigned k = 0; k < sizeof cases / sizeof cases[0]; k++) {
        fflush(stdout);
        pid_t pid = fork();
        if (!pid) {
            ctrl_slots = 20;
            air_ms = cases[k].jitter ? 20 : 2;
            air_busy_every = cases[k].every;
            air_busy_ms = cases[k].busy;
            air_jitter = cases[k].jitter;
            remote_t *s = spk_plays();
            run(30000);
            CHECK(seen("SPK ON") == 1 && seen("MIC REFAIRE") == 0, "%s : rien en temps ordinaire", cases[k].what);
            check_streaming(s, cases[k].what);
            uint32_t t0 = now;
            air_hold(300);
            run(8000);
            CHECK(seen("MIC REFAIRE") == 1 && redo_at() >= t0 + 300, "… un trou de 300 ms : dit une fois (%d), %u ms après son début",
                  seen("MIC REFAIRE"), (unsigned)(redo_at() - t0));
            run(120000);
            CHECK(seen("MIC REFAIRE") == 1, "… et rien de plus en deux minutes (%d)", seen("MIC REFAIRE") - 1);
            /* six autres trous de 300 ms, à des instants quelconques : tous dits, avec le même retard. L'ordinaire
             * repris à la fin de chacun est bien le plus bas de la liaison, pas un de ses à-coups. */
            unsigned lo = 9999, hi = 0;
            int said = 0;
            for (int i = 0; i < 6; i++) {
                int n0 = seen("MIC REFAIRE");
                air_hold(300);
                run(9000 + 370u * (unsigned)i);
                said += seen("MIC REFAIRE") == n0 + 1;
                if (redo_ms() < lo)
                    lo = redo_ms();
                if (redo_ms() > hi)
                    hi = redo_ms();
            }
            /* (de 280 à 380 ms selon l'instant où le trou tombe dans les à-coups de la liaison) */
            CHECK(said == 6 && lo >= 270 && hi <= 400, "… six autres trous de 300 ms : %d dits, retards de %u à %u ms", said, lo, hi);
            fflush(stdout);
            _exit(fails ? 1 : 0);
        }
        int st = 0;
        waitpid(pid, &st, 0);
        fails += !(WIFEXITED(st) && !WEXITSTATUS(st));
    }
    /* Pire : la radio est prise ailleurs 170 ms chaque seconde, le seuil est passé chaque seconde. Dit cinq fois,
     * puis le seuil monte à ce que fait cette liaison : plus rien, sauf un trou plus grand. */
    ctrl_slots = 20;
    air_busy_every = 1000;
    air_busy_ms = 170;
    remote_t *s = spk_plays();
    run(60000);
    int n = seen("MIC REFAIRE");
    CHECK(n >= 5 && n <= 7, "radio prise ailleurs 170 ms chaque seconde : dit %d fois, puis le seuil monte", n);
    check_streaming(s, "liaison agitée");
    run(60000);
    CHECK(seen("MIC REFAIRE") == n, "… et plus rien pendant la minute suivante (%d)", seen("MIC REFAIRE") - n);
    uint32_t t0 = now;
    air_hold(500);
    run(6000);
    CHECK(seen("MIC REFAIRE") == n + 1 && redo_at() >= t0 + 500, "… un trou de 500 ms y est encore dit, une fois (%d)", seen("MIC REFAIRE") - n);
    /* la liaison se calme : le seuil redescend, et un trou de 250 ms est dit de nouveau */
    air_busy_every = 0;
    run(60000);
    n = seen("MIC REFAIRE");
    air_hold(250);
    run(4000);
    CHECK(seen("MIC REFAIRE") == n + 1, "… la liaison calmée, un trou de 250 ms est dit de nouveau (%d)", seen("MIC REFAIRE") - n);
    for (int k = 0; k < 2; k++) {
        run(4000);
        n = seen("MIC REFAIRE");
        air_hold(250);
        run(4000);
        CHECK(seen("MIC REFAIRE") == n + 1, "… et le suivant, huit secondes après, aussi (%d)", seen("MIC REFAIRE") - n);
    }
}

/* Un contrôleur qui garde les paquets 250 ms pendant quatre secondes, puis 20 ms pendant quatre, et ainsi de
 * suite (des rafales de Wi-Fi) : un retard à chaque montée, une retombée à chaque descente. Cinq messages, puis
 * la liaison est tenue pour agitée, et la radio retrouve ses cinq secondes de calme. */
static void sc_trou_creneaux(void)
{
    ctrl_slots = 30;
    air_ms = 20;
    spk_plays();
    run(30000);
    CHECK(seen("MIC REFAIRE") == 0, "garde de 20 ms : rien");
    for (int i = 0; i < 15; i++) {
        air_ms = 250;
        run(4000);
        air_ms = 20;
        run(4000);
    }
    int n = seen("MIC REFAIRE");
    CHECK(n >= 5 && n <= 7, "garde de 250 ms quatre secondes sur huit, deux minutes durant : dit %d fois en tout", n);
    uint32_t last = redo_at();
    for (int i = 0; i < 15; i++) {
        air_ms = 250;
        run(4000);
        air_ms = 20;
        run(4000);
    }
    CHECK(seen("MIC REFAIRE") == n, "… et plus rien pendant les deux minutes suivantes (%d), le dernier message %u s plus tôt", seen("MIC REFAIRE") - n,
          (unsigned)((now - last) / 1000u));
    /* la liaison calmée, un trou est dit de nouveau */
    run(40000);
    air_hold(250);
    run(5000);
    CHECK(seen("MIC REFAIRE") == n + 1, "… la garde revenue à 20 ms pour de bon, un trou de 250 ms est dit (%d)", seen("MIC REFAIRE") - n);
}

/* Un trou dans les cinq premières secondes, sur une liaison aux à-coups : l'ordinaire, cherché à ce moment-là,
 * ne reste pas au niveau du trou (troisième relecture : il restait 70 ms trop haut, et un trou de 180 ms
 * n'était plus dit) */
static void sc_trou_depart(void)
{
    ctrl_slots = 20;
    air_ms = 2;
    air_busy_every = 200;
    air_busy_ms = 80;
    bt_on();
    remote_new("enceinte", SPK_ADDR, false);
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
    for (int i = 0; i < 800 && !seen("SPK ON"); i++)
        run(10);
    CHECK(seen("SPK ON") == 1, "liaison aux à-coups (radio prise ailleurs 80 ms toutes les 200 ms) : l'enceinte est reliée");
    run(2000);
    air_hold(400);
    run(28000);
    CHECK(seen("MIC REFAIRE") == 0, "un trou de 400 ms deux secondes après : rien (la radio mesure d'elle-même à la connexion)");
    for (int i = 0; i < 4; i++) {
        int n0 = seen("MIC REFAIRE");
        air_hold(190);
        run(9000 + 410u * (unsigned)i);
        CHECK(seen("MIC REFAIRE") == n0 + 1, "… puis un trou de 190 ms : dit (%d)", seen("MIC REFAIRE") - n0);
    }
}

/* Des retards qui s'ajoutent lentement : l'ordinaire ne les avale pas (relecture du 01/01/2027 : trois marches
 * de 100 ms, 330 ms de retard en tout, et pas un message) */
static void sc_trou_marches(void)
{
    static const char *const what[] = {"trois marches de 100 ms, à quinze secondes d'écart", "la garde monte de 1 à 400 ms en 45 secondes",
                                       "un palier de 110 ms, puis un trou de 140 ms", "plus rien ne passe pendant quinze secondes",
                                       "garde de 260 ms, et un trou de 100 ms"};
    for (int k = 0; k < 5; k++) {
        fflush(stdout);
        pid_t pid = fork();
        if (!pid) {
            ctrl_slots = 40;
            air_ms = k == 4 ? 260 : 1;
            spk_plays();
            run(30000);
            uint32_t t0 = now;
            int n;
            if (k == 0) {
                air_ms = 100;
                run(15000);
                CHECK(seen("MIC REFAIRE") == 0, "%s : la première ne fait rien dire", what[k]);
                air_ms = 200;
                run(15000);
                CHECK(seen("MIC REFAIRE") == 1 && redo_ms() >= 170 && redo_ms() <= 240, "… la deuxième est dite (%d), avec les deux ensemble (%u ms)",
                      seen("MIC REFAIRE"), redo_ms());
                air_ms = 300;
                run(15000);
                CHECK(seen("MIC REFAIRE") == 1, "… la troisième part de ce nouveau niveau : rien (%d)", seen("MIC REFAIRE") - 1);
            } else if (k == 1) {
                for (int i = 1; i <= 45; i++) {
                    air_ms = 1 + (uint32_t)i * 399 / 45;
                    run(1000);
                }
                run(10000);
                n = seen("MIC REFAIRE");
                CHECK(n >= 2 && n <= 4, "%s : dit %d fois en chemin", what[k], n);
            } else if (k == 2) {
                air_ms = 110;
                run(20000);
                CHECK(seen("MIC REFAIRE") == 0, "%s : le palier ne fait rien dire", what[k]);
                air_hold(140);
                run(5000);
                CHECK(seen("MIC REFAIRE") == 1 && redo_ms() >= 220 && redo_ms() <= 300, "… le trou est dit (%d), avec le palier (%u ms)",
                      seen("MIC REFAIRE"), redo_ms());
            } else if (k == 3) {
                air_hold(15000);
                run(15000);
                /* (redit toutes les deux secondes pour que la radio ne mesure pas au milieu ; au cinquième
                 * message la liaison passe pour agitée, et le retard est dit fini) */
                n = seen("MIC REFAIRE");
                CHECK(n >= 5 && n <= 7, "%s : dit %d fois pendant", what[k], n);
                run(10000);
                CHECK(seen("MIC REFAIRE") == n + 1 && redo_at() >= t0 + 15000, "… et une fois à la fin (%d), %u ms après le début",
                      seen("MIC REFAIRE") - n, (unsigned)(redo_at() - t0));
                run(60000);
                CHECK(seen("MIC REFAIRE") == n + 1, "… puis plus rien");
            } else {
                /* à la fin du trou tous les paquets gardés passent d'un coup : le retard tombe un instant, et
                 * l'ordinaire ne le suit pas */
                CHECK(seen("MIC REFAIRE") == 0, "%s : rien en temps ordinaire", what[k]);
                air_hold(100);
                run(60000);
                CHECK(seen("MIC REFAIRE") == 0, "… le trou ne fait rien dire, ni le retour du son ensuite (%d)", seen("MIC REFAIRE"));
                air_hold(300);
                run(6000);
                CHECK(seen("MIC REFAIRE") == 1, "… un trou de 300 ms est dit, une fois (%d)", seen("MIC REFAIRE"));
            }
            fflush(stdout);
            _exit(fails ? 1 : 0);
        }
        int st = 0;
        waitpid(pid, &st, 0);
        fails += !(WIFEXITED(st) && !WEXITSTATUS(st));
    }
}

/* Liaison lente : un paquet passe toutes les 40 ms, deux fois moins qu'il n'en faut, le temps que le contrôleur,
 * plein, se vide au compte-gouttes. Le son prend près d'une seconde de retard : vingt paquets au contrôleur
 * (0,4 s) et une demi-seconde à encoder, au-delà de laquelle le module saute. Chaque compte rendu du contrôleur
 * ne retire que les paquets passés. */
static unsigned redo_max_from(int from)
{
    unsigned m = 0;
    for (int i = from; i < n_evs; i++)
        if (!strncmp(evs[i], "MIC REFAIRE ", 12) && strtoul(evs[i] + 12, NULL, 10) > m)
            m = (unsigned)strtoul(evs[i] + 12, NULL, 10);
    return m;
}

static void sc_trou_lent(void)
{
    ctrl_slots = 20;
    remote_t *s = spk_plays();
    run(4000);
    int e0 = n_evs;
    uint32_t t0 = now;
    ctrl_in_max = 0;
    air_serial_ms = 40;
    run(1000);
    air_serial_ms = 0;
    run(8000);
    int n = seen_from(e0, "MIC REFAIRE");
    CHECK(ctrl_in_max >= 18, "liaison lente pendant une seconde : le contrôleur a gardé jusqu'à %d paquets", ctrl_in_max);
    CHECK(n >= 1 && n <= 3 && redo_at() >= t0 + 1000, "… dit %d fois, la dernière %u ms après le début", n, (unsigned)(redo_at() - t0));
    /* (à un paquet près, 20 ms : quand le contrôleur est plein, chaque paquet part pendant que la pile traite
     * le compte rendu du précédent, et son rang doit compter ce compte rendu) */
    CHECK(redo_max_from(e0) >= 877 && redo_max_from(e0) <= 897, "… avec le retard que le son a pris, contrôleur compris (%u ms pour 887)", redo_max_from(e0));
    check_streaming(s, "après la liaison lente");
    run(20000);
    CHECK(seen_from(e0, "MIC REFAIRE") == n, "… et plus rien ensuite");
    /* Un retard qui grandit de 190 ms par seconde, contrôleur pas encore plein : il n'est pas « posé », et le
     * retard dit est compté depuis l'ordinaire d'avant, pas depuis un ordinaire qui aurait suivi */
    run(30000);
    e0 = n_evs;
    t0 = now;
    air_serial_ms = 25;
    run(4000);
    air_serial_ms = 0;
    run(10000);
    CHECK(seen_from(e0, "MIC REFAIRE") >= 2 && seen_from(e0, "MIC REFAIRE") <= 4 && redo_at() >= t0 + 4000,
          "un paquet toutes les 25 ms pendant quatre secondes : dit %d fois, la dernière %u ms après le début", seen_from(e0, "MIC REFAIRE"),
          (unsigned)(redo_at() - t0));
    CHECK(redo_max_from(e0) >= 650, "… avec tout le retard pris (%u ms)", redo_max_from(e0));
    /* Le même, avec un contrôleur qui garde quarante paquets : rien n'attend d'être encodé, tout le retard est
     * chez lui. Dit quand il s'est posé, et de nouveau tant qu'il bouge ; le dernier message vient après sa
     * fin. */
    fflush(stdout);
    pid_t pid = fork();
    if (!pid) {
        fails = 0;
        ctrl_slots = 40;
        run(30000);
        e0 = n_evs;
        t0 = now;
        air_serial_ms = 25;
        run(3000);
        air_serial_ms = 0;
        run(10000);
        CHECK(seen_from(e0, "MIC REFAIRE") >= 2 && seen_from(e0, "MIC REFAIRE") <= 3 && redo_at() >= t0 + 4500,
              "contrôleur de quarante paquets, un paquet toutes les 25 ms pendant trois secondes : dit %d fois, la dernière %u ms après le début",
              seen_from(e0, "MIC REFAIRE"), (unsigned)(redo_at() - t0));
        CHECK(redo_max_from(e0) >= 400, "… avec le retard pris (%u ms)", redo_max_from(e0));
        fflush(stdout);
        _exit(fails ? 1 : 0);
    }
    int st = 0;
    waitpid(pid, &st, 0);
    fails += !(WIFEXITED(st) && !WEXITSTATUS(st));
}

/* La signalisation passe par la même liaison : ses paquets ne comptent pas pour du son en retard */
static void job_sig_burst(void *a, uint32_t burst, const uint8_t *d, uint16_t n)
{
    (void)d, (void)n;
    remote_t *r = a;
    if (!burst || !r->sig || !r->started)
        return;
    uint8_t seid = (uint8_t)(r->target << 2);
    for (uint32_t i = 0; i < burst; i++)
        r_cmd(r, SI_GETCAP, &seid, 1, 1 + i);
    post(500, job_sig_burst, r, burst, NULL, 0);
}

/* Une autre liaison (un téléphone) a son propre trafic : le contrôleur en rend compte tous les 5 ms */
static void job_foreign(void *a, uint32_t x, const uint8_t *d, uint16_t n)
{
    (void)a, (void)x, (void)d, (void)n;
    uint8_t e[7] = {HCI_EVENT_NUMBER_OF_COMPLETED_PACKETS, 5, 1, 0x23, 0x01, 1, 0};
    hci_emit(e, sizeof e);
    post(5, job_foreign, NULL, 0, NULL, 0);
}

static void sc_trou_signalisation(void)
{
    ctrl_slots = 20;
    air_ms = 20;
    remote_t *s = spk_plays();
    ctrl_in_max = 0;
    post(10, job_sig_burst, s, 6, NULL, 0);
    post(10, job_foreign, NULL, 0, NULL, 0);
    run(30000);
    CHECK(seen("MIC REFAIRE") == 0 && ctrl_in_max >= 6, "l'enceinte interroge le poste par rafales de six demandes (%d paquets en route au plus) : rien (%d)",
          ctrl_in_max, seen("MIC REFAIRE"));
    check_streaming(s, "pendant les rafales");
    /* (les comptes rendus de l'autre liaison, qui continuent pendant le trou, ne sont pas pris pour ceux de
     * l'enceinte) */
    uint32_t t0 = now;
    air_hold(200);
    run(4000);
    CHECK(seen("MIC REFAIRE") == 1 && redo_at() >= t0 + 200, "… et un trou de 200 ms au milieu des rafales est dit, une fois (%d)", seen("MIC REFAIRE"));
    CHECK(redo_ms() >= 170 && redo_ms() <= 260, "… avec le retard du son seul (%u ms)", redo_ms());
    /* et une liaison lente, où le contrôleur se vide au compte-gouttes pendant que la signalisation continue :
     * le rang de chaque paquet de son compte tout ce qui est parti sur la liaison */
    run(40000);
    int e0 = n_evs;
    air_serial_ms = 40;
    run(1000);
    air_serial_ms = 0;
    run(8000);
    CHECK(seen_from(e0, "MIC REFAIRE") >= 1 && redo_max_from(e0) >= 700 && redo_max_from(e0) <= 950,
          "… liaison lente pendant une seconde, au milieu des rafales : dit, avec le retard du son (%u ms pour 0,85 s)", redo_max_from(e0));
}

/* Si les comptes rendus du contrôleur n'arrivaient pas jusqu'au module, il lui reste le compte que tient la pile
 * (signalisation comprise) : les trous sont vus quand même */
static void sc_trou_sans_comptes(void)
{
    nocp_off = true;
    spk_plays();
    run(30000);
    CHECK(seen("SPK ON") == 1 && seen("MIC REFAIRE") == 0, "sans comptes rendus : rien en temps ordinaire");
    spk_rx_gap = 0;
    uint32_t t0 = now;
    air_hold(250);
    run(4000);
    CHECK(spk_rx_gap >= 250 && seen("MIC REFAIRE") == 1 && redo_at() >= t0 + 250, "… un trou de 250 ms : dit une fois (%d)", seen("MIC REFAIRE"));
    CHECK(redo_ms() >= 200 && redo_ms() <= 300, "… avec le retard pris (%u ms)", redo_ms());
    run(20000);
    CHECK(seen("MIC REFAIRE") == 1, "… et plus rien ensuite");
}

/* L'appareil était déjà relié quand il a été choisi pour enceinte : sa liaison est retrouvée par son adresse */
static void sc_trou_adoptee(void)
{
    bt_on();
    remote_t *s = remote_new("enceinte", SPK_ADDR, false);
    s->cod = 0x5A020C;      /* (classe d'un téléphone : le poste le garde quand il appelle de lui-même) */
    remote_connect(s, 100);
    run(1500);
    CHECK(seen("SINK ON") == 1 && s->sig, "l'appareil appelle de lui-même et reste relié");
    bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
    run(12000);
    CHECK(seen("SPK ON") == 1 && seen("MIC REFAIRE") == 0, "choisi pour enceinte sur cette liaison : le son part");
    spk_rx_gap = 0;
    air_hold(200);
    run(3000);
    CHECK(spk_rx_gap >= 200 && seen("MIC REFAIRE") == 1, "plus rien ne passe pendant 200 ms (%u ms sans son) : dit une fois (%d)",
          (unsigned)spk_rx_gap, seen("MIC REFAIRE"));
}

/* Le flux suspendu puis repris : toujours dit, même juste après un autre message, même sans nouvelle connexion */
static void sc_trou_suspensions(void)
{
    remote_t *s = spk_plays();
    /* un téléphone se relie une seconde après un trou : sa reprise tombe moins de deux secondes après le message
     * du trou, et doit être dite quand même (elle attend son tour) */
    air_hold(300);
    run(1700);
    CHECK(seen("MIC REFAIRE") == 1, "un trou de 300 ms : dit (%d)", seen("MIC REFAIRE"));
    uint32_t t0 = now, said = redo_at();
    spk_rx_gap = 0;
    phone_arrives(true);
    run(6000);
    CHECK(spk_rx_gap >= 900, "un téléphone se relie aussitôt après : le son vers l'enceinte est suspendu (%u ms sans son)", (unsigned)spk_rx_gap);
    CHECK(seen("MIC REFAIRE") == 2 && redo_at() >= t0 + 900 && redo_at() >= said + 2000,
          "… et sa reprise est dite elle aussi (%d), %u ms après l'arrivée du téléphone, %u ms après le message du trou",
          seen("MIC REFAIRE"), (unsigned)(redo_at() - t0), (unsigned)(redo_at() - said));
    /* l'enceinte met elle-même le flux en pause (sa touche), le poste le relance : pas de nouvelle connexion,
     * la radio ne mesurerait pas d'elle-même */
    run(10000);
    int n0 = seen("MIC REFAIRE"), on0 = seen("SPK ON");
    uint8_t seid = (uint8_t)(s->target << 2);
    t0 = now;
    r_cmd(s, SI_SUSPEND, &seid, 1, 1);
    run(2500);
    CHECK(s->started && seen("SPK ON") == on0, "l'enceinte met le flux en pause, le poste le relance, sans nouvelle connexion");
    CHECK(seen("MIC REFAIRE") == n0 + 1, "… c'est dit à la radio (%d)", seen("MIC REFAIRE") - n0);
    check_streaming(s, "après la pause de l'enceinte");
    /* et un trou une seconde après la relance est dit aussi : les cinq secondes du départ ne s'appliquent pas */
    n0 = seen("MIC REFAIRE");
    r_cmd(s, SI_SUSPEND, &seid, 1, 1);
    run(1000);
    air_hold(400);
    run(5000);
    CHECK(seen("MIC REFAIRE") == n0 + 2, "pause, relance, puis un trou de 400 ms une seconde après : la relance et le trou sont dits (%d)",
          seen("MIC REFAIRE") - n0);
    /* avec un contrôleur qui garde chaque paquet 180 ms : à la relance le contrôleur se remplit de nouveau, ce
     * n'est pas un retard (l'ordinaire d'avant la pause vaut toujours) */
    fflush(stdout);
    pid_t pid = fork();
    if (!pid) {
        fails = 0;
        ctrl_slots = 30;
        air_ms = 180;
        bt_command("SPK OFF");
        run(3000);
        int e0 = n_evs;
        bt_command("SPK CONNECT " SPK_ADDR " Enceinte");
        run(40000);
        CHECK(seen_from(e0, "SPK ON") == 1 && seen_from(e0, "MIC REFAIRE") == 0, "garde de 180 ms : rien en temps ordinaire");
        r_cmd(s, SI_SUSPEND, &seid, 1, 1);
        run(20000);
        CHECK(s->started && seen_from(e0, "MIC REFAIRE") == 1, "… pause de l'enceinte, relance : dit une fois, pas deux (%d)", seen_from(e0, "MIC REFAIRE"));
        fflush(stdout);
        _exit(fails ? 1 : 0);
    }
    int st = 0;
    waitpid(pid, &st, 0);
    fails += !(WIFEXITED(st) && !WEXITSTATUS(st));
}

/* Toutes les tailles de paquet : cinq trames (enceinte aux petits paquets), sept, huit, et onze trames en deux
 * morceaux pour le contrôleur (longs paquets, débit plus bas) */
static void sc_trou_paquets(void)
{
    static const struct {
        uint16_t mtu;
        uint8_t bitpool;
        int frames, parts;
    } cases[] = {{672, 0x35, 5, 1}, {895, 0x35, 7, 1}, {1691, 0x35, 8, 1}, {1691, 40, 11, 2}};
    for (unsigned k = 0; k < sizeof cases / sizeof cases[0]; k++) {
        fflush(stdout);
        pid_t pid = fork();
        if (!pid) {
            spk_mtu = cases[k].mtu;
            CAPS[9] = cases[k].bitpool;
            remote_t *s = spk_plays();
            run(12000);
            int f0 = s->media_frames, m0 = s->rx_media;
            run(1000);
            int per = s->rx_media - m0 ? (s->media_frames - f0) / (s->rx_media - m0) : 0;
            CHECK(seen("SPK ON") == 1 && per == cases[k].frames && s->bad_media == 0 && seen("MIC REFAIRE") == 0,
                  "paquets de %d trames (%d attendues), en %d morceau(x) : le son part, rien n'est dit", per, cases[k].frames, cases[k].parts);
            air_hold(60);
            run(3000);
            CHECK(seen("MIC REFAIRE") == 0, "… un trou de 60 ms : rien");
            spk_rx_gap = 0;
            uint32_t t0 = now;
            air_hold(250);
            run(4000);
            CHECK(spk_rx_gap >= 250 && seen("MIC REFAIRE") == 1 && redo_at() >= t0 + 250,
                  "… un trou de 250 ms : dit une fois (%d)", seen("MIC REFAIRE"));
            CHECK(redo_ms() >= 200 && redo_ms() <= 300, "… avec le retard pris (%u ms)", redo_ms());
            run(20000);
            CHECK(seen("MIC REFAIRE") == 1, "… et plus rien ensuite");
            fflush(stdout);
            _exit(fails ? 1 : 0);
        }
        int st = 0;
        waitpid(pid, &st, 0);
        fails += !(WIFEXITED(st) && !WEXITSTATUS(st));
    }
}

static const struct {
    const char *name, *title;
    void (*fn)(void);
} scenarios[] = {
    {"seule", "enceinte seule (référence)", sc_enceinte_seule},
    {"tel-enceinte", "téléphone en lecture, puis enceinte ordinaire", sc_telephone_puis_enceinte},
    {"enceinte-tel", "enceinte, puis téléphone", sc_enceinte_puis_telephone},
    {"tel-traine", "enceinte, puis un téléphone dont l'appairage traîne ou échoue", sc_telephone_qui_traine},
    {"prise", "téléphone, puis enceinte dont le récepteur est déjà pris", sc_enceinte_prise},
    {"curieuse", "téléphone, puis enceinte qui interroge tous nos points de flux", sc_enceinte_curieuse},
    {"jumelle", "téléphone, puis enceinte qui veut configurer notre récepteur", sc_enceinte_jumelle},
    {"jumelle-directe", "la même, sans demander nos capacités d'abord", sc_enceinte_jumelle_directe},
    {"refuse", "téléphone, puis enceinte qui refuse notre configuration", sc_enceinte_refuse},
    {"occupee", "téléphone, puis enceinte occupée (refus faute de place)", sc_enceinte_occupee},
    {"eteinte", "téléphone, puis enceinte éteinte", sc_enceinte_eteinte},
    {"revient", "enceinte gardée qui rappelle le poste d'elle-même", sc_revient},
    {"revient-tel", "la même, téléphone relié", sc_revient_tel},
    {"revient-config", "la même, et elle configure elle-même notre source", sc_revient_config},
    {"revient-config-tard", "la même, qui s'y met 1,4 s après", sc_revient_config_tard},
    {"revient-config-croisee", "la même, qui s'y met en même temps que le poste", sc_revient_config_croisee},
    {"revient-prise", "la même, mais son récepteur est pris ailleurs", sc_revient_prise},
    {"ensemble", "téléphone et enceinte gardée arrivent en même temps", sc_ensemble},
    {"reessayer", "enceinte gardée absente, téléphone en lecture, puis « Réessayer »", sc_reessayer},
    {"tel-part", "téléphone et enceinte, le téléphone s'en va, puis « SPK OFF »", sc_telephone_part},
    {"perdue", "téléphone et enceinte, l'enceinte s'éteint puis revient", sc_enceinte_perdue},
    {"tel-lent", "téléphone lent, puis enceinte", sc_telephone_lent},
    {"volume", "volume propre de l'enceinte mis au maximum", sc_volume},
    {"volume-ouverte", "la même, qui ouvre elle-même sa commande", sc_volume_ouverte},
    {"volume-refuse", "enceinte qui refuse qu'on règle son volume", sc_volume_refuse},
    {"volume-muette", "enceinte qui ne répond pas à la demande de volume", sc_volume_muette},
    {"volume-absent", "enceinte sans commande", sc_volume_absent},
    {"volume-tel", "volume de l'enceinte, avec un téléphone relié", sc_volume_tel},
    {"volume-interrompu", "enceinte lâchée ou éteinte pendant l'ouverture de sa commande", sc_volume_interrompu},
    {"debit", "débit du son de l'enceinte selon ce que la radio du module porte", sc_debit},
    {"interrompu", "son vers l'enceinte interrompu : la radio est prévenue", sc_son_interrompu},
    {"trou-garde", "le contrôleur garde longtemps chaque paquet : le retard se juge au-dessus de l'ordinaire", sc_trou_garde},
    {"trou-agitee", "liaison irrégulière : un trou dit une fois, jamais de message sans fin", sc_trou_agitee},
    {"trou-marches", "retards qui s'ajoutent, qui durent, qui tombent un instant", sc_trou_marches},
    {"trou-creneaux", "contrôleur qui garde les paquets par rafales : cinq messages, pas un par rafale", sc_trou_creneaux},
    {"trou-depart", "trou dans les premières secondes sur une liaison aux à-coups", sc_trou_depart},
    {"trou-lent", "liaison lente : le contrôleur se vide au compte-gouttes", sc_trou_lent},
    {"trou-signalisation", "la signalisation ne compte pas pour du son en retard", sc_trou_signalisation},
    {"trou-sans-comptes", "trous vus même sans les comptes rendus du contrôleur", sc_trou_sans_comptes},
    {"trou-adoptee", "appareil déjà relié quand il est choisi pour enceinte", sc_trou_adoptee},
    {"trou-suspensions", "flux suspendu puis repris : téléphone qui se relie, pause de l'enceinte", sc_trou_suspensions},
    {"trou-paquets", "trous, selon la taille des paquets de l'enceinte", sc_trou_paquets},
};
#define N_SC (int)(sizeof scenarios / sizeof scenarios[0])

int main(int argc, char **argv)
{
    const char *only = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-v"))
            verbose = true;
        else
            only = argv[i];
    }
    setvbuf(stdout, NULL, _IOLBF, 0);
    int bad = 0, ran = 0;
    for (int i = 0; i < N_SC; i++) {
        if (only && strcmp(only, scenarios[i].name))
            continue;
        ran++;
        printf("%s : %s\n", scenarios[i].name, scenarios[i].title);
        fflush(stdout);
        pid_t pid = fork();
        if (!pid) {
            scenarios[i].fn();
            fflush(stdout);
            _exit(fails ? 1 : 0);
        }
        int st = 0;
        waitpid(pid, &st, 0);
        if (!WIFEXITED(st)) {
            printf("    ARRÊT du scénario (signal %d)\n", WTERMSIG(st));
            bad++;
        } else if (WEXITSTATUS(st)) {
            bad++;
        }
    }
    printf("%d scénario(s), %d en échec\n", ran, bad);
    return bad ? 1 : 0;
}
