#include "memoire.h"

#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "mbedtls/platform.h"
#include "sdkconfig.h"

#ifndef CONFIG_MBEDTLS_CUSTOM_MEM_ALLOC
#error "sdkconfig périmé (CONFIG_MBEDTLS_CUSTOM_MEM_ALLOC manque) : supprimez le fichier sdkconfig et recompilez"
#endif

static const char *TAG = "memoire";

/* La mémoire interne qui compte : celle des données. MALLOC_CAP_INTERNAL seul compte aussi la fin de
 * la mémoire du code (IRAM), où ne tiennent que des mots de 32 bits : personne ne s'en sert. */
#define INTERNE (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)

/* ---------------------------------------------------------------- mémoire externe */

static bool checked, ext_seen, ext_ok;

/* La mémoire externe (PSRAM) n'est pas contrôlée par ESP-IDF au démarrage : son contrôle arrête le
 * modem pour toujours si elle est en panne. On l'essaie ici, et on s'en passe si elle ne tient pas. */
static void ext_check(void)
{
    if (checked)
        return;
    checked = true;
    const size_t n = 64 * 1024 / sizeof(uint32_t);
    uint32_t *p = heap_caps_malloc(n * sizeof(uint32_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p)
        return;
    ext_seen = true;
    bool ok = true;
    for (int pass = 0; pass < 2 && ok; pass++) {
        uint32_t seed = pass ? 0xA5A5A5A5u : 0x5A5A5A5Au;
        for (size_t i = 0; i < n; i++)
            p[i] = seed ^ (uint32_t)(i * 2654435761u);
        for (size_t i = 0; i < n && ok; i++)
            ok = p[i] == (seed ^ (uint32_t)(i * 2654435761u));
    }
    heap_caps_free(p);
    ext_ok = ok;
}

bool memoire_ext_ok(void)
{
    ext_check();
    return ext_ok;
}

/* mbedTLS (HTTPS du replay, mais aussi le WPA2 du Wi-Fi, donc le mode mise à jour) : en mémoire
 * externe de préférence, pour laisser l'interne au Bluetooth, et en mémoire interne à défaut. */
static void *tls_calloc(size_t n, size_t size)
{
    if (ext_ok)
        return heap_caps_calloc_prefer(n, size, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

/* ---------------------------------------------------------------- bloc gardé d'un redémarrage à l'autre */

/* Où était le bloc avant le redémarrage. Mémoire interne non effacée au démarrage du programme. */
#define GARDE_MAGIC 0x47415244u     /* « GARD » */
/* Le tas range ses propres liens dans les premiers octets d'un bloc libre, donc dans ceux de ce bloc
 * à chaque démarrage, avant qu'il soit pris : ce début n'est pas donné à l'appelant. */
#define GARDE_TETE 16u
static __NOINIT_ATTR struct {
    uint32_t magic;
    void *at;
    size_t n;
} garde;

void *memoire_garde(size_t n, bool *kept)
{
    /* Avant le contrôle de la mémoire externe : c'est alors sa première allocation depuis le
     * démarrage, toujours au même endroit, et le contrôle, qui écrit dans ce qu'il prend, passe
     * plus loin. */
    bool first = !checked;
    uint8_t *raw = first ? heap_caps_malloc(n + GARDE_TETE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : NULL;
    ext_check();
    if (raw && !ext_ok) {
        heap_caps_free(raw);
        raw = NULL;
    }
    if (!raw && !first && ext_ok)
        raw = heap_caps_malloc(n + GARDE_TETE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    bool ext = raw != NULL;
    if (!raw)
        raw = heap_caps_malloc(n + GARDE_TETE, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    void *p = raw ? raw + GARDE_TETE : NULL;
    /* Le contenu n'est celui d'avant que si le courant n'a pas été coupé entre-temps : la radio
     * éteint le module pendant sa veille, et une mémoire sans courant rend n'importe quoi. En
     * mémoire externe il faut aussi que le contrôle ne soit pas passé dessus. */
    esp_reset_reason_t why = esp_reset_reason();
    bool restarted = why == ESP_RST_SW || why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT ||
                     why == ESP_RST_WDT;
    *kept = p && restarted && (first || !ext) && garde.magic == GARDE_MAGIC && garde.at == p && garde.n == n;
    garde.magic = p ? GARDE_MAGIC : 0;
    garde.at = p;
    garde.n = n;
    return p;
}

/* ---------------------------------------------------------------- allocations refusées */

/* Appelée par ESP-IDF quand une allocation échoue, depuis la tâche (ou l'interruption) qui la
 * demandait : on note, et memoire_poll() l'écrit plus tard. `fn` est un texte en flash : il n'est
 * lu que là-bas. */
static volatile uint32_t refus_n, refus_caps;
static volatile size_t refus_size;
static const char *volatile refus_fn;

static void IRAM_ATTR refused(size_t size, uint32_t caps, const char *fn)
{
    refus_size = size;
    refus_caps = caps;
    refus_fn = fn;
    refus_n = refus_n + 1;
}

/* ---------------------------------------------------------------- mémoire interne basse */

/* Les piles des tâches, le contrôleur Bluetooth, le Wi-Fi et FreeRTOS (une file ou un verrou par
 * connexion : une centaine d'octets) ne prennent que de la mémoire interne. Quand il en reste peu,
 * malloc() la leur laisse : tous ses blocs, même petits, vont d'abord en mémoire externe. Essai
 * tests/rpqemu : avec 3 Ko d'interne en miettes, plus aucune connexion ne s'ouvrait sans cela. */
#define BASSE 8000u
#define REVENUE 14000u
static bool low;

static void adjust(void)
{
    if (!ext_ok)
        return;
    size_t left = heap_caps_get_free_size(INTERNE);
    if (!low && left < BASSE) {
        low = true;
        heap_caps_malloc_extmem_enable(0);
        ESP_LOGW(TAG, "mémoire interne basse (%u octets libres) : malloc() sert d'abord la mémoire externe, même pour les petits blocs",
                 (unsigned)left);
    } else if (low && left > REVENUE) {
        low = false;
        heap_caps_malloc_extmem_enable(MEMOIRE_INTERNE_MAX);
        ESP_LOGI(TAG, "mémoire interne revenue (%u octets libres) : malloc() comme d'habitude", (unsigned)left);
    }
}

void memoire_trace(const char *when)
{
    adjust();
    ESP_LOGI(TAG, "%s : interne %u octets libres (plus grand bloc %u, au plus bas %u), externe %u libres", when,
             (unsigned)heap_caps_get_free_size(INTERNE),
             (unsigned)heap_caps_get_largest_free_block(INTERNE),
             (unsigned)heap_caps_get_minimum_free_size(INTERNE), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

static atomic_uint noted;

void memoire_note(unsigned what)
{
    atomic_fetch_or(&noted, what);
}

void memoire_poll(void)
{
    /* plus bas de la mémoire interne : dit une fois par palier franchi */
    static const uint16_t steps[] = {16000, 12000, 8000, 6000, 4000, 3000, 2000, 1000};
    static unsigned step;
    static uint32_t told;
    unsigned what = atomic_exchange(&noted, 0);
    if (what) {
        char when[80];
        snprintf(when, sizeof when, "%s%s%s%s%s", what & MEMOIRE_BT ? "Bluetooth en marche" : "",
                 (what & MEMOIRE_BT) && (what & ~MEMOIRE_BT) ? ", " : "", what & MEMOIRE_WIFI ? "Wi-Fi relié" : "",
                 (what & MEMOIRE_WIFI) && (what & MEMOIRE_PAGE) ? ", " : "", what & MEMOIRE_PAGE ? "page en service" : "");
        memoire_trace(when);
    }
    adjust();
    uint32_t n = refus_n;
    if (n != told) {
        uint32_t caps = refus_caps;
        const char *fn = refus_fn;
        ESP_LOGW(TAG, "%lu allocation(s) refusée(s), la dernière de %u octets en mémoire %s (%s) ; interne : %u libres, plus grand bloc %u",
                 (unsigned long)(n - told), (unsigned)refus_size,
                 caps & MALLOC_CAP_SPIRAM ? "externe" : caps & (MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA) ? "interne" : "au choix",
                 fn ? fn : "?", (unsigned)heap_caps_get_free_size(INTERNE),
                 (unsigned)heap_caps_get_largest_free_block(INTERNE));
        told = n;
    }
    size_t least = heap_caps_get_minimum_free_size(INTERNE);
    unsigned s = step;
    while (s < sizeof steps / sizeof steps[0] && least < steps[s])
        s++;
    if (s != step) {
        step = s;
        memoire_trace("mémoire interne au plus bas depuis le démarrage");
    }
}

/* ---------------------------------------------------------------- démarrage */

void memoire_init(void)
{
    ext_check();
    if (!ext_seen)
        ESP_LOGW(TAG, "pas de mémoire externe : pas de replay, le reste fonctionne");
    else if (!ext_ok)
        ESP_LOGE(TAG, "mémoire externe défaillante : elle n'est pas utilisée");
    mbedtls_platform_set_calloc_free(tls_calloc, heap_caps_free);
    /* malloc() : tout bloc de plus de MEMOIRE_INTERNE_MAX octets d'abord en mémoire externe, et elle
     * sert de repli aux plus petits quand l'interne est pleine. Sans cet appel, malloc() ne sert que
     * la mémoire interne (CONFIG_SPIRAM_USE_CAPS_ALLOC), et les bibliothèques d'ESP-IDF, client HTTP
     * en tête, ne connaissent que malloc(). Le réglage équivalent d'ESP-IDF (CONFIG_SPIRAM_USE_MALLOC)
     * n'est pas pris : il se servirait aussi d'une mémoire externe qui n'a pas passé le contrôle. */
    if (ext_ok)
        heap_caps_malloc_extmem_enable(MEMOIRE_INTERNE_MAX);
    heap_caps_register_failed_alloc_callback(refused);
    memoire_trace("mémoire au démarrage");
}
