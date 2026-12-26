#include "traces.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_cpu_utils.h"
#include "esp_debug_helpers.h"
#include "esp_memory_utils.h"
#include "esp_private/cache_utils.h"
#include "esp_private/esp_psram_extram.h"
#include "esp_private/panic_internal.h"
#include "esp_random.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "link.h"
#include "memoire.h"

static const char *TAG = "journal";

/* L'anneau des traces, en mémoire externe : ses 12 Ko manquaient à la mémoire interne (memoire.h).
 * Un redémarrage du programme ne l'efface pas (memoire_garde) ; il est perdu quand la radio coupe le
 * module. */
static jrncat_ring_t *ring;
static jrncat_t cat;
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static vprintf_like_t serial;
static bool ready;

/* ---------------------------------------------------------------- arrêt sur erreur */

/* Ce que le module faisait quand il s'est arrêté : noté par le gestionnaire d'ESP-IDF, devant lequel
 * l'éditeur de liens place cette fonction (CMakeLists.txt, --wrap), lu au démarrage suivant. Les
 * adresses se traduisent en noms de fonctions avec le fichier .elf de la version (addr2line). */
#define CRASH_MAGIC 0x41525231u     /* « ARR1 » */
#define CRASH_DEPTH 12
static __NOINIT_ATTR struct {
    uint32_t magic;
    uint32_t pc;
    int core;
    uint32_t n;
    uint32_t stack[CRASH_DEPTH];
    char why[40];
    char task[16];
} crash;

void __real_esp_panic_handler(panic_info_t *info);

void IRAM_ATTR __wrap_esp_panic_handler(panic_info_t *info)
{
    crash.magic = 0;
    crash.pc = (uint32_t)info->addr;
    crash.core = info->core;
    crash.n = 0;
    crash.why[0] = crash.task[0] = 0;
    if (info->reason)
        for (unsigned i = 0; i < sizeof crash.why - 1 && info->reason[i]; i++) {
            crash.why[i] = info->reason[i];
            crash.why[i + 1] = 0;
        }
    TaskHandle_t t = xTaskGetCurrentTaskHandleForCore(info->core);
    const char *name = t ? pcTaskGetName(t) : NULL;
    if (name)
        for (unsigned i = 0; i < sizeof crash.task - 1 && name[i]; i++) {
            crash.task[i] = name[i];
            crash.task[i + 1] = 0;
        }
    if (info->frame) {
        const XtExcFrame *f = info->frame;
        esp_backtrace_frame_t bt = {.pc = (uint32_t)f->pc, .sp = (uint32_t)f->a1, .next_pc = (uint32_t)f->a0, .exc_frame = f};
        crash.stack[crash.n++] = esp_cpu_process_stack_pc(bt.pc);
        while (crash.n < CRASH_DEPTH && bt.next_pc && esp_backtrace_get_next_frame(&bt))
            crash.stack[crash.n++] = esp_cpu_process_stack_pc(bt.pc);
    }
    crash.magic = CRASH_MAGIC;
    /* L'anneau des traces est en mémoire externe : ses dernières lignes sont encore dans le cache, que
     * le redémarrage jette. Sans cette recopie, le journal rendait des caractères quelconques à leur
     * place (poste du 26/12/2026). Pas si le cache est coupé : l'arrêt est tombé pendant une écriture en
     * flash, et y toucher en provoquerait un second. */
    if (ring && esp_ptr_external_ram(ring) && spi_flash_cache_enabled())
        esp_psram_extram_writeback_cache();
    __real_esp_panic_handler(info);
}

static char reset_text[40] = "inconnue";

const char *traces_reset_text(void)
{
    return reset_text;
}

static void boot_report(void)
{
    esp_reset_reason_t why = esp_reset_reason();
    snprintf(reset_text, sizeof reset_text, "%s",
             why == ESP_RST_POWERON ? "mise sous tension ou réveil du poste" : why == ESP_RST_EXT ? "broche de reset"
             : why == ESP_RST_SW ? "redémarrage voulu" : why == ESP_RST_PANIC ? "arrêt sur erreur"
             : why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT || why == ESP_RST_WDT ? "chien de garde"
             : why == ESP_RST_BROWNOUT ? "baisse de tension" : why == ESP_RST_DEEPSLEEP ? "sommeil" : "inconnue");
    bool crashed = why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT || why == ESP_RST_WDT;
    if (crashed)
        ESP_LOGE(TAG, "le module s'était arrêté : %s", reset_text);
    else
        ESP_LOGI(TAG, "démarrage du module %s : %s", esp_app_get_description()->version, reset_text);
    if (crash.magic == CRASH_MAGIC && crashed) {
        char calls[CRASH_DEPTH * 11 + 1] = "";
        crash.why[sizeof crash.why - 1] = crash.task[sizeof crash.task - 1] = 0;
        for (uint32_t i = 0; i < crash.n && i < CRASH_DEPTH; i++)
            snprintf(calls + strlen(calls), sizeof calls - strlen(calls), " 0x%08lx", (unsigned long)crash.stack[i]);
        ESP_LOGE(TAG, "cause : %s, tâche %s, cœur %d, à l'adresse 0x%08lx (version %s)", crash.why[0] ? crash.why : "?",
                 crash.task[0] ? crash.task : "?", crash.core, (unsigned long)crash.pc, esp_app_get_description()->version);
        ESP_LOGE(TAG, "pile d'appels :%s", calls);
    }
    crash.magic = 0;
}

/* ---------------------------------------------------------------- prise des traces */

/* Ligne commencée, pas encore finie. La bibliothèque Wi-Fi d'ESP-IDF écrit chacune des siennes en
 * trois fois : son en-tête (« I (1234) wifi: »), le texte, le retour à la ligne. Rangés un par un,
 * les morceaux faisaient deux lignes dans le journal du poste, « wifi: » puis le texte sans nom. */
static char part[JRNCAT_LINE + 8];
static size_t part_n;
static TaskHandle_t part_task;

/* Appelée par ESP-IDF pour chaque trace, depuis la tâche qui l'écrit. La ligne est mise en forme une
 * fois pour l'anneau, puis part sur le port série comme avant. */
static int hook(const char *fmt, va_list ap)
{
    char line[JRNCAT_LINE + 8];
    va_list copy;
    va_copy(copy, ap);
    int n = vsnprintf(line, sizeof line, fmt, copy);
    va_end(copy);
    if (n > 0) {
        size_t len = (size_t)n < sizeof line ? (size_t)n : sizeof line - 1;
        bool whole = line[len - 1] == '\n';
        TaskHandle_t me = xTaskGetCurrentTaskHandle();
        portENTER_CRITICAL_SAFE(&mux);
        if (part_n && part_task != me) {
            /* une autre tâche écrit pendant ce temps : la ligne commencée part telle quelle */
            jrncat_put(&cat, part, part_n);
            part_n = 0;
        }
        if (!part_n && whole) {
            jrncat_put(&cat, line, len);
        } else {
            size_t k = len < sizeof part - part_n ? len : sizeof part - part_n;
            memcpy(part + part_n, line, k);
            part_n += k;
            part_task = me;
            if (whole || part_n == sizeof part) {
                jrncat_put(&cat, part, part_n);
                part_n = 0;
            }
        }
        portEXIT_CRITICAL_SAFE(&mux);
    }
    return serial ? serial(fmt, ap) : vprintf(fmt, ap);
}

static SemaphoreHandle_t reply_sem;
static SemaphoreHandle_t ask_lock;   /* une demande à la radio à la fois */

void traces_init(void)
{
    bool kept;
    reply_sem = xSemaphoreCreateBinary();
    ask_lock = xSemaphoreCreateMutex();
    ring = memoire_garde(sizeof *ring, &kept);
    if (ring) {
        if (!kept)
            ring->magic = 0;    /* ce bloc ne vient pas d'un redémarrage du programme : anneau vide */
        jrncat_init(&cat, ring, (uint16_t)esp_random());
        ready = true;
        serial = esp_log_set_vprintf(hook);
        /* Redémarrage voulu (mise à jour, sortie du mode mise à jour) : les dernières lignes de
         * l'anneau sont encore dans le cache de la mémoire externe, que le redémarrage jette. Le
         * journal les rendait en caractères quelconques (poste du 26/12/2026, 18:17:22). L'arrêt
         * sur erreur fait la même recopie dans son gestionnaire, plus haut. */
        if (esp_ptr_external_ram(ring))
            esp_register_shutdown_handler(esp_psram_extram_writeback_cache);
    }
    boot_report();
}

/* ---------------------------------------------------------------- liaison */

bool traces_fill(uint8_t *zone, uint8_t seq)
{
    if (!ready)
        return false;
    portENTER_CRITICAL(&mux);
    bool ok = jrncat_fill(&cat, zone, seq, esp_log_timestamp());
    portEXIT_CRITICAL(&mux);
    return ok;
}

void traces_fate(uint8_t seq, bool arrived)
{
    if (!ready)
        return;
    portENTER_CRITICAL(&mux);
    jrncat_fate(&cat, seq, arrived);
    portEXIT_CRITICAL(&mux);
}

void traces_lost(void)
{
    if (!ready)
        return;
    portENTER_CRITICAL(&mux);
    jrncat_lost(&cat);
    portEXIT_CRITICAL(&mux);
}

uint32_t traces_module_tail(size_t max)
{
    if (!ready)
        return 0;
    portENTER_CRITICAL(&mux);
    uint32_t pos = jrncat_tail(&cat, max);
    portEXIT_CRITICAL(&mux);
    return pos;
}

size_t traces_module_read(uint32_t *pos, char *buf, size_t n)
{
    if (!ready)
        return 0;
    portENTER_CRITICAL(&mux);
    size_t k = jrncat_read(&cat, pos, buf, n);
    portEXIT_CRITICAL(&mux);
    return k;
}

/* ---------------------------------------------------------------- demandes à la radio */

/* Une demande à la fois : la page (tâche du serveur web) en fait, la déclaration d'un bug (bug.c)
 * aussi, d'où le verrou des trois fonctions à la fin de ce fichier. Les réponses arrivent par la tâche
 * des commandes (traces_command) et, pour les octets du journal, par celle de la liaison (traces_rx). */
static jrncat_state_t state;
static volatile bool state_on, state_got;
static uint32_t block_cap;
static jrncat_piece_t piece;
static volatile bool piece_on;
static jrncat_etat_t *etat;         /* alloué à la première demande de la page, gardé ensuite */
static volatile bool etat_on;
static uint16_t next_id;

#define REPLY_MS 1500u              /* sans nouvelle de la radio aussi longtemps : elle ne répond pas */

void traces_rx(const uint8_t *zone)
{
    if (!piece_on)
        return;
    portENTER_CRITICAL(&mux);
    jrncat_piece_rx(&piece, zone);
    portEXIT_CRITICAL(&mux);
    xSemaphoreGive(reply_sem);
}

bool traces_command(const char *cmd)
{
    if (!strncmp(cmd, "JRN ", 4)) {
        jrncat_state_t s;
        if (jrncat_state_msg(cmd, &s)) {
            if (state_on) {
                state = s;
                state_got = true;
            }
            if (s.ok)
                block_cap = s.cap;
        } else if (piece_on) {
            portENTER_CRITICAL(&mux);
            jrncat_piece_msg(&piece, cmd);
            portEXIT_CRITICAL(&mux);
        }
        if (reply_sem)
            xSemaphoreGive(reply_sem);
        return true;
    }
    if (!strncmp(cmd, "ETAT ", 5)) {
        if (etat_on)
            jrncat_etat_msg(etat, cmd);
        if (reply_sem)
            xSemaphoreGive(reply_sem);
        return true;
    }
    return false;
}

static traces_result_t journal_state_once(jrncat_state_t *s)
{
    memset(s, 0, sizeof *s);
    if (!link_is_up())
        return TRACES_SILENT;
    xSemaphoreTake(reply_sem, 0);
    state_got = false;
    state_on = true;
    link_event("JRN ?");
    TickType_t t0 = xTaskGetTickCount();
    while (!state_got && xTaskGetTickCount() - t0 < pdMS_TO_TICKS(REPLY_MS))
        xSemaphoreTake(reply_sem, pdMS_TO_TICKS(100));
    state_on = false;
    if (!state_got)
        return TRACES_SILENT;
    *s = state;
    return s->ok ? TRACES_OK : TRACES_ABSENT;
}

uint32_t traces_block_cap(void)
{
    return block_cap;
}

static traces_result_t piece_once(uint32_t seq, uint32_t off, uint8_t *buf, uint32_t cap, jrncat_piece_t *out)
{
    memset(out, 0, sizeof *out);
    if (!link_is_up())
        return TRACES_SILENT;
    if (!++next_id)
        next_id = 1;
    portENTER_CRITICAL(&mux);
    jrncat_piece_begin(&piece, next_id, buf, cap);
    piece_on = true;
    portEXIT_CRITICAL(&mux);
    xSemaphoreTake(reply_sem, 0);
    link_event("JRN GET %u %lu %lu", next_id, (unsigned long)seq, (unsigned long)off);
    /* Tant que des octets arrivent, on attend ; REPLY_MS sans rien de neuf, on renonce */
    TickType_t progress = xTaskGetTickCount();
    uint32_t got = 0;
    bool done = false, go = false;
    while (!done && xTaskGetTickCount() - progress < pdMS_TO_TICKS(REPLY_MS)) {
        xSemaphoreTake(reply_sem, pdMS_TO_TICKS(50));
        portENTER_CRITICAL(&mux);
        done = jrncat_piece_done(&piece);
        if (piece.got != got || piece.go != go) {
            got = piece.got;
            go = piece.go;
            progress = xTaskGetTickCount();
        }
        portEXIT_CRITICAL(&mux);
    }
    portENTER_CRITICAL(&mux);
    piece_on = false;
    piece.buf = NULL;
    *out = piece;
    portEXIT_CRITICAL(&mux);
    return !done || out->broken ? TRACES_SILENT : out->err ? TRACES_ABSENT : TRACES_OK;
}

static bool etat_once(char *json, size_t size)
{
    if (!link_is_up())
        return false;
    if (!etat && !(etat = malloc(sizeof *etat)))
        return false;
    xSemaphoreTake(reply_sem, 0);
    jrncat_etat_begin(etat);
    etat_on = true;
    link_event("ETAT ?");
    TickType_t progress = xTaskGetTickCount();
    int n = 0;
    while (!etat->done && xTaskGetTickCount() - progress < pdMS_TO_TICKS(REPLY_MS)) {
        xSemaphoreTake(reply_sem, pdMS_TO_TICKS(100));
        if (etat->n != n) {
            n = etat->n;
            progress = xTaskGetTickCount();
        }
    }
    etat_on = false;
    bool ok = etat->done && etat->len < size;
    if (ok)
        memcpy(json, etat->json, etat->len + 1);
    return ok;
}

/* ---------------------------------------------------------------- une demande à la fois */

static void ask_take(void)
{
    if (ask_lock)
        xSemaphoreTake(ask_lock, portMAX_DELAY);
}

static void ask_give(void)
{
    if (ask_lock)
        xSemaphoreGive(ask_lock);
}

traces_result_t traces_journal_state(jrncat_state_t *s)
{
    ask_take();
    traces_result_t r = journal_state_once(s);
    ask_give();
    return r;
}

traces_result_t traces_piece(uint32_t seq, uint32_t off, uint8_t *buf, uint32_t cap, jrncat_piece_t *out)
{
    ask_take();
    traces_result_t r = piece_once(seq, off, buf, cap, out);
    ask_give();
    return r;
}

bool traces_etat(char *json, size_t size)
{
    ask_take();
    bool ok = etat_once(json, size);
    ask_give();
    return ok;
}
