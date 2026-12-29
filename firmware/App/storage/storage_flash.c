/* Stockage des réglages et des stations dans les deux derniers secteurs (128 Kio) de la banque 2.
 *
 * Journal à double secteur : chaque écriture ajoute un enregistrement {en-tête, données} aligné
 * sur le mot flash de 32 octets ; la lecture prend le dernier enregistrement valide de la clé.
 * Quand le secteur actif est plein, on recopie la dernière version de chaque clé dans l'autre
 * secteur (effacé), qui devient actif. (Le code tient à cheval sur les deux banques depuis qu'il
 * est logé derrière le chargeur : un effacement de secteur suspend les lectures de la banque 2
 * pendant une à deux secondes.)
 *
 * Coupure de courant pendant une écriture. Sur le H7, un mot de flash à moitié écrit ne se relit
 * pas : il lève une faute (erreur ECC double). Deux règles en découlent :
 *   - on n'écrit jamais sur une zone qui n'est pas vierge ;
 *   - toute lecture du journal note d'abord où elle en est (guard_at). Si une faute survient,
 *     storage_fault() range cette adresse dans un registre de sauvegarde du RTC et redémarre ; le
 *     journal de ce secteur s'arrête désormais là, et la prochaine écriture le recopie ailleurs.
 * Sans cela, un seul enregistrement coupé faisait redémarrer la carte en boucle, sans issue.
 */
#include <string.h>

#include "FreeRTOS.h"
#include "log.h"
#include "semphr.h"
#include "stm32h7xx_hal.h"
#include "storage_backend.h"

#define SECTOR_SIZE (128u * 1024u)
#define SECTOR_A 6u   /* 0x081C0000 */
#define SECTOR_B 7u   /* 0x081E0000 */
#define WORD 32u
#define MAGIC 0x52524556u   /* « RREV » */
#define MAX_RECORD (32u * 1024u)

typedef struct {
    uint32_t magic;
    uint16_t key;
    uint16_t len;
    uint32_t seq;           /* numéro de génération du secteur */
    uint32_t crc;           /* CRC-32 des données */
    uint8_t pad[16];
} rec_hdr_t;                /* un mot flash */

extern uint32_t __storage_start;
extern RTC_HandleTypeDef hrtc;
static SemaphoreHandle_t lock;
static uint32_t active_base, write_off, generation;

/* Registre de sauvegarde n° 2 du RTC (0 : heure réglée, 1 : dernier réveil sonné) */
#define GUARD_REG RTC_BKP_DR2
static uint32_t bad_addr;            /* un mot illisible commence ici : fin forcée du journal, 0 = aucun */
/* Pour le journal : écritures depuis le démarrage, et pourquoi la dernière n'a pas tenu dans le secteur. Un
 * changement de secteur efface l'autre, ce qui arrête le poste une à deux secondes (plus haut) : savoir à quel
 * rythme le secteur se remplit dit s'il faut s'en occuper (poste du 29/12/2026 : effacement en pleine écoute,
 * deux secondes après la mesure du retard de l'enceinte). */
static uint32_t writes, written;
static const char *full_why;
static volatile uint32_t guard_at;   /* enregistrement en cours de lecture, 0 hors lecture */

static bool in_sector(uint32_t addr, uint32_t base)
{
    return addr >= base && addr < base + SECTOR_SIZE;
}

/* La lecture doit-elle s'arrêter avant cette position ? */
static bool beyond(uint32_t base, uint32_t off)
{
    return bad_addr && in_sector(bad_addr, base) && base + off >= bad_addr;
}

/* Appelé par le gestionnaire de faute (stm32h7xx_it.c) avant tout autre traitement */
void storage_fault(void)
{
    if (!guard_at)
        return;
    RTC->BKP2R = guard_at;
    NVIC_SystemReset();
}

static uint32_t sector_base(uint32_t sector)
{
    return (uint32_t)&__storage_start + (sector - SECTOR_A) * SECTOR_SIZE;
}

static uint32_t crc32(const uint8_t *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++)
            c = c & 1 ? (c >> 1) ^ 0xEDB88320u : c >> 1;
    }
    return ~c;
}

static uint32_t rec_size(uint16_t len)
{
    return WORD + (len + WORD - 1) / WORD * WORD;
}

static bool erased(const void *p, size_t n)
{
    const uint32_t *w = p;
    for (size_t i = 0; i < n / 4; i++)
        if (w[i] != 0xFFFFFFFFu)
            return false;
    return true;
}

/* Parcourt un secteur : renvoie la position libre et la génération */
static uint32_t scan_sector(uint32_t base, uint32_t *gen)
{
    uint32_t off = 0;
    *gen = 0;
    while (off + WORD <= SECTOR_SIZE && !beyond(base, off)) {
        guard_at = base + off;
        const rec_hdr_t *h = (const rec_hdr_t *)(base + off);
        if (h->magic != MAGIC) {
            if (erased(h, WORD))
                break;
            off += WORD;   /* mot corrompu mais lisible : on le saute */
            continue;
        }
        *gen = h->seq;
        off += rec_size(h->len);
    }
    guard_at = 0;
    return off;
}

static void invalidate(uint32_t addr, uint32_t len)
{
    SCB_InvalidateDCache_by_Addr((uint32_t *)(addr & ~31u), (int32_t)(len + 64));
}

static bool erase(uint32_t sector)
{
    FLASH_EraseInitTypeDef e = {0};
    uint32_t err;
    e.TypeErase = FLASH_TYPEERASE_SECTORS;
    e.Banks = FLASH_BANK_2;
    e.Sector = sector;
    e.NbSectors = 1;
    e.VoltageRange = FLASH_VOLTAGE_RANGE_3;
    HAL_FLASH_Unlock();
    HAL_StatusTypeDef st = HAL_FLASHEx_Erase(&e, &err);
    HAL_FLASH_Lock();
    invalidate(sector_base(sector), SECTOR_SIZE);
    if (st == HAL_OK && bad_addr && in_sector(bad_addr, sector_base(sector))) {
        bad_addr = 0;      /* le mot illisible vient d'être effacé */
        HAL_RTCEx_BKUPWrite(&hrtc, GUARD_REG, 0);
    }
    return st == HAL_OK;
}

static bool program(uint32_t addr, const uint8_t *src, uint32_t len)
{
    static uint8_t word[WORD] __attribute__((aligned(32)));
    bool ok = true;
    HAL_FLASH_Unlock();
    for (uint32_t i = 0; i < len && ok; i += WORD) {
        uint32_t n = len - i < WORD ? len - i : WORD;
        memset(word, 0xFF, WORD);
        memcpy(word, src + i, n);
        ok = HAL_FLASH_Program(FLASH_TYPEPROGRAM_FLASHWORD, addr + i, (uint32_t)word) == HAL_OK;
    }
    HAL_FLASH_Lock();
    invalidate(addr, len);
    return ok;
}

static bool append(uint32_t base, uint32_t *off, uint16_t key, const void *data, uint16_t len, uint32_t gen)
{
    if (*off + rec_size(len) > SECTOR_SIZE || beyond(base, *off)) {
        full_why = beyond(base, *off) ? "mot illisible" : "secteur plein";
        return false;
    }
    /* Jamais sur une zone qui n'est pas vierge. Après une coupure pendant l'écriture des données,
     * l'en-tête manque et la position libre retombe sur des mots déjà écrits : les reprogrammer les
     * rendrait illisibles. L'appelant recopie alors le journal dans l'autre secteur. */
    guard_at = base + *off;
    bool blank = erased((const void *)(base + *off), rec_size(len));
    guard_at = 0;
    if (!blank) {
        full_why = "écriture coupée auparavant";
        return false;
    }
    rec_hdr_t h;
    memset(&h, 0xFF, sizeof h);
    h.magic = MAGIC;
    h.key = key;
    h.len = len;
    h.seq = gen;
    h.crc = crc32(data, len);
    /* données d'abord, en-tête ensuite : un enregistrement n'est valide qu'une fois complet */
    full_why = "écriture refusée par la mémoire";
    if (!program(base + *off + WORD, data, len))
        return false;
    if (!program(base + *off, (const uint8_t *)&h, WORD))
        return false;
    *off += rec_size(len);
    return true;
}

static const rec_hdr_t *find(uint32_t base, uint16_t key)
{
    const rec_hdr_t *last = NULL;
    uint32_t off = 0;
    while (off + WORD <= SECTOR_SIZE && !beyond(base, off)) {
        guard_at = base + off;
        const rec_hdr_t *h = (const rec_hdr_t *)(base + off);
        if (h->magic != MAGIC) {
            if (erased(h, WORD))
                break;
            off += WORD;
            continue;
        }
        if (h->key == key && h->len <= MAX_RECORD && off + rec_size(h->len) <= SECTOR_SIZE &&
            !beyond(base, off + rec_size(h->len) - 1) && crc32((const uint8_t *)h + WORD, h->len) == h->crc)
            last = h;
        off += rec_size(h->len);
    }
    guard_at = 0;
    return last;
}

static uint32_t other_base(void)
{
    return sector_base(active_base == sector_base(SECTOR_A) ? SECTOR_B : SECTOR_A);
}

static void init_once(void)
{
    if (lock)
        return;
    lock = xSemaphoreCreateMutex();
    /* Une lecture du journal a levé une faute au démarrage précédent : s'arrêter avant ce mot */
    uint32_t mark = HAL_RTCEx_BKUPRead(&hrtc, GUARD_REG);
    if (mark % WORD == 0 && (in_sector(mark, sector_base(SECTOR_A)) || in_sector(mark, sector_base(SECTOR_B)))) {
        bad_addr = mark;
        LOGW("store", "journal illisible à partir de %08lx (écriture coupée) : il sera recopié", (unsigned long)mark);
    }
    uint32_t ga, gb;
    uint32_t oa = scan_sector(sector_base(SECTOR_A), &ga);
    uint32_t ob = scan_sector(sector_base(SECTOR_B), &gb);
    if (oa == 0 && ob == 0) {
        active_base = sector_base(SECTOR_A);
        write_off = 0;
        generation = 1;
    } else if (gb > ga) {
        active_base = sector_base(SECTOR_B);
        write_off = ob;
        generation = gb;
    } else {
        active_base = sector_base(SECTOR_A);
        write_off = oa;
        generation = ga;
    }
    LOG("store", "secteur %c, %lu octets utilisés", active_base == sector_base(SECTOR_A) ? 'A' : 'B',
        (unsigned long)write_off);
}

size_t storage_read(store_key_t key, void *buf, size_t max)
{
    init_once();
    xSemaphoreTake(lock, portMAX_DELAY);
    const rec_hdr_t *h = find(active_base, key);
    /* Une recopie coupée en route laisse le nouveau secteur incomplet : l'ancien a encore la clé */
    if (!h)
        h = find(other_base(), key);
    size_t n = 0;
    if (h && h->len <= max) {
        n = h->len;
        memcpy(buf, (const uint8_t *)h + WORD, n);
    }
    xSemaphoreGive(lock);
    return n;
}

/* Bascule sur l'autre secteur en y recopiant la dernière version des autres clés */
static bool compact(uint16_t skip_key)
{
    uint32_t other = active_base == sector_base(SECTOR_A) ? SECTOR_B : SECTOR_A;
    if (!erase(other))
        return false;
    uint32_t nbase = sector_base(other), noff = 0;
    for (uint16_t key = 1; key <= 8; key++) {
        if (key == skip_key)
            continue;
        const rec_hdr_t *h = find(active_base, key);
        if (h && !append(nbase, &noff, key, (const uint8_t *)h + WORD, h->len, generation + 1))
            return false;
    }
    active_base = nbase;
    write_off = noff;
    generation++;
    return true;
}

bool storage_write(store_key_t key, const void *buf, size_t len)
{
    if (len > MAX_RECORD)
        return false;
    init_once();
    xSemaphoreTake(lock, portMAX_DELAY);
    bool ok = append(active_base, &write_off, key, buf, (uint16_t)len, generation);
    if (!ok) {
        uint32_t old = active_base, was = write_off;
        const char *cause = full_why;
        ok = compact((uint16_t)key) && append(active_base, &write_off, key, buf, (uint16_t)len, generation);
        log_write(ok ? LOG_INFO : LOG_ERROR, "store", "compactage %s (%s à %lu octets, clé %u de %u octets ; depuis le démarrage, %lu "
                  "écritures, %lu octets)", ok ? "ok" : "ERREUR", cause, (unsigned long)was, (unsigned)key, (unsigned)len,
                  (unsigned long)writes, (unsigned long)written);
        /* L'ancien secteur garde un mot illisible : l'effacer maintenant que tout est recopié,
         * sinon sa relecture lèverait de nouveau la faute après une coupure de courant */
        if (ok && bad_addr && in_sector(bad_addr, old))
            erase(old == sector_base(SECTOR_A) ? SECTOR_A : SECTOR_B);
    }
    writes++;
    written += rec_size((uint16_t)len);
    xSemaphoreGive(lock);
    return ok;
}
