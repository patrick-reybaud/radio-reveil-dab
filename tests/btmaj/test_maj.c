/* Mise à jour de la radio, de bout en bout, sur le poste : le vrai chargeur (boot.c) et le vrai
 * fwupdate.c, face à une flash interne et une flash externe simulées.
 *
 * Les flashs se comportent comme les vraies : un effacement met tout à 1, une écriture ne sait que
 * passer des bits à 0, et une coupure de courant laisse l'opération en cours à moitié faite. Dans la
 * flash interne, un mot ou un secteur à moitié écrit ne se relit plus : comme sur le H7 (erreur ECC
 * double), le lire lève une faute. Après chaque démarrage, l'application lancée doit être, octet pour
 * octet, l'une des versions connues.
 */
#include <setjmp.h>
#include <signal.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "host.h"
#include "FreeRTOS.h"
#include "task.h"
#include "btlink_proto.h"
#include "fw_stage.h"
#include "fwupdate.h"
#include "stm32h747i_discovery.h"
#include "stm32h747i_discovery_qspi.h"

int boot_main(void);
void HardFault_Handler(void);
void host_boot_ram_lost(void);
void host_app_ram_clear(void);

int verbose;
static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); } } while (0)

/* ---------------------------------------------------------------- matériel simulé */

/* Flash interne : deux vues de la même mémoire. `host_flash`, celle du processeur, est en lecture
 * seule, et interdite là où une écriture a été coupée ; `sim`, celle de l'essai, voit tout. La
 * protection se pose par pages de 16 Kio : plus large qu'un mot, donc plus sévère que la vraie. */
#define FLASH_SIZE 0x200000u
#define PAGE 0x4000u
uint8_t *host_flash, host_boot[0x500] __attribute__((aligned(32)));
static uint8_t *sim;
static bool poisoned[FLASH_SIZE / PAGE];
static uint8_t qspi[0x900000];
DWT_TypeDef dwt;
GPIO_TypeDef gpio_c;
IWDG_TypeDef iwdg1;
static uint32_t now_ms, button_until;
static bool dog_on;
static volatile bool in_boot;
static volatile int ecc_faults;
static int int_erases;                     /* effacements de la flash interne */
static bool spoil_backup;                  /* abîmer en silence la prochaine page écrite dans la sauvegarde */
static int spoil_words;                    /* et autant d'écritures du mot 0x30000 de la flash interne */
static bool expect_dead, dead;             /* le chargeur n'a plus rien à lancer, et c'est attendu */
uint32_t host_flash_errors;                /* drapeaux d'erreur de la flash interne, restés levés */
static bool weak_cell;                     /* une cellule faible : chaque relecture relève un drapeau (ECC corrigé) */
static int settings_wipes;                 /* effacements des secteurs de réglages */

enum { GO_APP = 1, GO_RESET, GO_CUT, GO_DEAD };
static jmp_buf where;

static void poison(uint32_t off, uint32_t len, bool on)
{
    for (uint32_t p = off / PAGE; p <= (off + len - 1) / PAGE; p++)
        poisoned[p] = on;
    mprotect(host_flash + off / PAGE * PAGE, ((off + len - 1) / PAGE - off / PAGE + 1) * PAGE, on ? PROT_NONE : PROT_READ);
}

static void on_fault(int sig, siginfo_t *si, void *ctx)
{
    const uint8_t *a = si->si_addr;
    if (!in_boot || a < host_flash || a >= host_flash + FLASH_SIZE) {
        static const char m[] = "ÉCHEC : faute hors du chargeur (application lancée avec un mot à moitié écrit ?)\n";
        if (write(2, m, sizeof m - 1)) {
        }
        _exit(1);
    }
    ecc_faults++;
    HardFault_Handler();
}

static void flash_map(void)
{
    char name[32];
    snprintf(name, sizeof name, "/btmaj%d", (int)getpid());
    int fd = shm_open(name, O_CREAT | O_EXCL | O_RDWR, 0600);
    shm_unlink(name);
    if (fd < 0 || ftruncate(fd, FLASH_SIZE)) {
        perror("flash simulée");
        exit(1);
    }
    sim = mmap(NULL, FLASH_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    host_flash = mmap(NULL, FLASH_SIZE, PROT_READ, MAP_SHARED, fd, 0);
    if (sim == MAP_FAILED || host_flash == MAP_FAILED) {
        perror("flash simulée");
        exit(1);
    }
    struct sigaction sa = {.sa_sigaction = on_fault, .sa_flags = SA_SIGINFO | SA_NODEFER};
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGSEGV, &sa, NULL);
}

/* Coupure : à la n-ième opération de flash (effacement, page ou mot écrit) */
static uint32_t ops, cut_at;
static uint32_t rng = 1;
static uint32_t rnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    return rng ^= rng << 5;
}
/* Nature de chaque opération, relevée pendant une mise à jour sans coupure : les mots recopiés en
 * flash interne, par milliers et tous pareils, ne sont pas tous coupés (voir worth_cutting) */
#define OPS_MAX 100000
static bool op_is_word[OPS_MAX + 2], recording;
static bool cut_now(bool word)
{
    if (++ops < OPS_MAX && recording)
        op_is_word[ops] = word;
    return ops == cut_at;
}
static bool worth_cutting(uint32_t k)
{
    return !op_is_word[k] || !op_is_word[k - 1] || !op_is_word[k + 1] || k % 23 == 0;
}

TickType_t xTaskGetTickCount(void) { return now_ms; }
uint32_t HAL_GetTick(void) { return now_ms; }
void HAL_IncTick(void) {}
void vTaskDelay(TickType_t n) { now_ms += n; }
static int blinks;
void HAL_Delay(uint32_t ms)
{
    now_ms += ms;
    if (ms >= 150 && ++blinks > 20) {      /* boucles finales du chargeur : plus rien à lancer */
        if (expect_dead)
            longjmp(where, GO_DEAD);
        printf("ÉCHEC : le chargeur n'a rien à lancer (opération %u)\n", ops);
        exit(1);
    }
}
void BSP_LED_Toggle(int l) { (void)l; }
GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *g, uint32_t pin) { return now_ms < button_until ? GPIO_PIN_SET : GPIO_PIN_RESET; }
HAL_StatusTypeDef HAL_IWDG_Init(IWDG_HandleTypeDef *h) { dog_on = h->Init.Reload == 4095; return HAL_OK; }
void test_start_app(void) { in_boot = false; longjmp(where, GO_APP); }
void NVIC_SystemReset(void) { longjmp(where, GO_RESET); }

static void half_program(uint8_t *f, const uint8_t *d, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++)
        f[i] &= d[i] | (uint8_t)rnd();     /* une partie des bits seulement */
}
static void half_erase(uint8_t *f, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++)
        f[i] |= (uint8_t)rnd();
}

HAL_StatusTypeDef HAL_FLASHEx_Erase(FLASH_EraseInitTypeDef *e, uint32_t *err)
{
    uint32_t off = (e->Banks == FLASH_BANK_2 ? 0x100000u : 0) + e->Sector * 0x20000u;
    if (host_flash_errors) {
        host_flash_errors = 0;             /* la HAL rend l'erreur et efface les drapeaux */
        return HAL_ERROR;
    }
    if (off >= 0x1C0000) {                 /* réglages : seulement par le geste de secours */
        settings_wipes++;
        memset(sim + off, 0xFF, 0x20000);
        return HAL_OK;
    }
    CHECK(off >= 0x20000);                 /* jamais le chargeur */
    int_erases++;
    if (cut_now(false)) {
        half_erase(sim + off, 0x20000);
        poison(off, 0x20000, true);
        longjmp(where, GO_CUT);
    }
    memset(sim + off, 0xFF, 0x20000);
    poison(off, 0x20000, false);
    return HAL_OK;
}
HAL_StatusTypeDef host_flash_program(uint32_t addr, const uint8_t *d)
{
    uint32_t off = addr - 0x08000000u;
    CHECK(addr % 32 == 0 && off >= 0x20000 && off < 0x1C0000);
    if (host_flash_errors) {
        host_flash_errors = 0;
        return HAL_ERROR;
    }
    if (weak_cell)
        host_flash_errors = 3;             /* la relecture qui suivra lèvera un drapeau */
    for (int i = 0; i < 32; i++)
        if (sim[off + i] != 0xFF)
            return HAL_ERROR;              /* mot déjà écrit : à ne pas faire sur le H7 */
    if (cut_now(true)) {
        half_program(sim + off, d, 32);
        poison(off, 32, true);
        longjmp(where, GO_CUT);
    }
    memcpy(sim + off, d, 32);
    if (off == 0x30000 && spoil_words > 0 && sim[off]) {
        spoil_words--;
        sim[off] &= (uint8_t)(sim[off] - 1);   /* un bit de moins, sans erreur signalée */
    }
    return HAL_OK;
}

int32_t BSP_QSPI_Init(uint32_t i, BSP_QSPI_Init_t *init) { return BSP_ERROR_NONE; }
int32_t BSP_QSPI_Read(uint32_t i, uint8_t *d, uint32_t a, uint32_t n) { memcpy(d, qspi + a, n); return BSP_ERROR_NONE; }
int32_t BSP_QSPI_Write(uint32_t inst, uint8_t *d, uint32_t a, uint32_t n)
{
    CHECK(a % 2 == 0 && n % 2 == 0);       /* deux puces en parallèle */
    while (n) {
        uint32_t p = 256 - a % 256 < n ? 256 - a % 256 : n;
        if (cut_now(false)) {
            half_program(qspi + a, d, p);
            longjmp(where, GO_CUT);
        }
        for (uint32_t i = 0; i < p; i++)
            qspi[a + i] &= d[i];
        for (uint32_t i = 0; spoil_backup && a >= FWBACKUP_IMG_ADDR && i < p; i++)
            if (qspi[a + i]) {
                qspi[a + i] &= (uint8_t)(qspi[a + i] - 1);    /* un bit de moins */
                spoil_backup = false;
            }
        a += p, d += p, n -= p;
    }
    return BSP_ERROR_NONE;
}
int32_t BSP_QSPI_EraseBlock(uint32_t i, uint32_t a, BSP_QSPI_Erase_t size)
{
    CHECK(a % size == 0);
    if (cut_now(false)) {
        half_erase(qspi + a, size);
        longjmp(where, GO_CUT);
    }
    memset(qspi + a, 0xFF, size);
    return BSP_ERROR_NONE;
}

static char sent[64];
bool btlink_send(const char *t) { snprintf(sent, sizeof sent, "%s", t); return true; }
/* journal (storage/journal.c) : rangé en flash avant un redémarrage voulu */
static int journal_syncs;
void journal_sync(uint32_t ms) { (void)ms; journal_syncs++; }

/* ---------------------------------------------------------------- versions d'essai */

typedef struct {
    uint32_t size;
    uint8_t *data;
    bool crash, no_link, no_ui, no_poll;   /* défauts : plante au démarrage, modem muet, interface figée,
                                            * tâche de liaison bloquée */
} version_t;
static version_t A, B, C, D;

static void make(version_t *v, uint32_t size, const char *name, uint32_t seed)
{
    memset(v, 0, sizeof *v);
    v->size = size;
    v->data = malloc(size);
    rng = seed;
    for (uint32_t i = 0; i < size; i++)
        v->data[i] = (uint8_t)rnd();
    uint32_t vec[2] = {0x20020000u, FW_APP_BASE + 0x2001u};
    fw_info_t info = {.magic = FW_INFO_MAGIC};
    snprintf(info.version, sizeof info.version, "%s", name);
    memcpy(v->data, vec, sizeof vec);
    memcpy(v->data + FW_INFO_OFFSET, &info, sizeof info);
}

static version_t *running(void)
{
    version_t *all[] = {&A, &B, &C, &D};
    for (unsigned i = 0; i < 4; i++) {
        if (memcmp(sim + 0x20000, all[i]->data, all[i]->size))
            continue;
        for (uint32_t p = 0x20000 / PAGE; p <= (0x20000 + all[i]->size - 1) / PAGE; p++)
            if (poisoned[p])
                return NULL;               /* un mot de l'image ne se relit pas */
        return all[i];
    }
    return NULL;
}
uint32_t host_app_size(void) { return running()->size; }

static void factory(void)                  /* A programmée par câble, flash externe vierge */
{
    memset(sim, 0xFF, FLASH_SIZE);
    poison(0, FLASH_SIZE, false);
    memset(qspi, 0xFF, sizeof qspi);
    memcpy(sim + 0x20000, A.data, A.size);
    fw_boot_info_t bi = {FW_BOOT_MAGIC, FW_BOOT_VERSION};
    memcpy(host_boot + FW_INFO_OFFSET, &bi, sizeof bi);
    button_until = 0;
    B.crash = B.no_link = B.no_ui = B.no_poll = C.crash = false;
    host_flash_errors = 0;
    weak_cell = false;
    memset(sim + 0x1C0000, 0x5A, 0x40000); /* des réglages */
    ops = cut_at = 0;
}

/* ---------------------------------------------------------------- vie de la radio */

static version_t *offer;                    /* à envoyer dès que l'application tourne */
static bool accepted;                      /* son fichier a été accepté */
static int starts;
static fwupdate_info_t info;

/* Le modem passe un fichier à l'application ; son verdict est dans `sent` */
static void send_file(const version_t *n, bool expect_go)
{
    char m[48];
    snprintf(m, sizeof m, "FILE BEGIN %u", n->size);
    fwupdate_message(m);
    if (expect_go) {
        CHECK(!strcmp(sent, "FILE GO"));
        CHECK(fwupdate_active() && fwupdate_hold());
    }
    while (fwupdate_active() && fwupdate_offset() < n->size) {
        uint8_t pk[960] = {0};
        uint32_t off = fwupdate_offset(), len = n->size - off < sizeof pk ? n->size - off : (uint32_t)sizeof pk;
        memcpy(pk, n->data + off, len);
        fwupdate_data(off, pk, (len + 3) & ~3u);
    }
    accepted = true;                       /* à partir d'ici l'en-tête peut être écrit */
    snprintf(m, sizeof m, "FILE END %08x", bl_crc32(0, n->data, n->size));
    fwupdate_message(m);
}

/* L'application en marche pendant `ms` */
static void app_run(uint32_t ms)
{
    version_t *v = running();
    if (v->crash)
        return;
    fwupdate_init();
    for (uint32_t t = 0; t < ms; t += 50) {
        now_ms += 50;
        if (!v->no_poll)
            fwupdate_poll(!v->no_link && t > 1500);
        if (!v->no_ui)
            fwupdate_ui_alive();
        if (offer && t == 3000) {
            const version_t *n = offer;
            offer = NULL;
            send_file(n, true);
            CHECK(!strcmp(sent, "FILE OK"));
        }
    }
    fwupdate_get(&info);
}

/* Mise sous tension, puis autant de redémarrages que nécessaire. Retourne la version qui tourne
 * encore au bout de 5 minutes. */
static version_t *power_on(void)
{
    static volatile int boots;
    boots = 0;
    for (;;) {
        if (++boots > 12) {
            printf("ÉCHEC : redémarre sans fin\n");
            exit(1);
        }
        blinks = 0;
        dog_on = false;
        uint32_t off = button_until ? button_until : 0;
        now_ms = 0;                        /* le temps repart à chaque démarrage, le bouton aussi */
        button_until = off;
        host_app_ram_clear();
        int why = setjmp(where);
        if (!why) {
            in_boot = true;
            boot_main();
        }
        in_boot = false;
        if (why == GO_APP) {
            starts++;
            version_t *v = running();
            CHECK(v != NULL);              /* jamais une version à moitié recopiée */
            CHECK(dog_on);
            if (!v)
                return NULL;
            button_until = 0;
            now_ms = 0;
            app_run(300000);
            if (v->crash || v->no_ui)      /* le chien de garde redémarre la carte : on recommence, 5 fois */
                if (boots < 6)
                    continue;
            return v;
        }
        if (why == GO_DEAD) {
            dead = true;
            return NULL;
        }
        if (why == GO_CUT) {
            cut_at = 0;                    /* le courant revient */
            host_boot_ram_lost();
        }
    }
}

static void title(const char *t) { printf("— %s\n", t); }

int main(int argc, char **argv)
{
    verbose = argc > 1;
    flash_map();
    make(&A, 150004, "0.4.0", 11);
    make(&B, 171236, "0.5.0", 22);
    make(&C, 160400, "0.6.0", 33);
    make(&D, 1100004, "0.7.0", 44);        /* comme la vraie : à cheval sur les deux banques de la flash */

    title("bonne version : installée, confirmée, gardée");
    factory();
    offer = &B;
    CHECK(power_on() == &B);
    CHECK(info.result == FWUP_INSTALLED && info.news == 1 && !strcmp(info.result_version, "0.5.0"));
    CHECK(!fwupdate_hold());               /* confirmée : la radio peut dormir */
    uint32_t total_ops = ops;
    starts = 0;
    for (int i = 0; i < 6; i++)
        CHECK(power_on() == &B);
    CHECK(starts == 6 && info.result == FWUP_INSTALLED && info.news == 0);
    CHECK(ops == total_ops);               /* plus aucune écriture ensuite */

    title("image prête pendant qu'un réveil sonne : la radio attend pour redémarrer");
    factory();
    {
        host_app_ram_clear();
        now_ms = 0;
        fwupdate_init();
        int why = setjmp(where);
        static volatile uint32_t t;
        static volatile bool ringing;
        if (!why) {
            ringing = true;
            for (t = 0; t < 1200000; t += 50) {
                now_ms += 50;
                if (t == 3000) {
                    send_file(&B, true);
                    CHECK(!strcmp(sent, "FILE OK"));
                }
                ringing = t < 900000;              /* quinze minutes de sonnerie et de rappels */
                fwupdate_defer(ringing);
                fwupdate_poll(true);
                fwupdate_ui_alive();
            }
        }
        CHECK(why == GO_RESET && !ringing && t <= 900100);
        CHECK(running() == &A);                    /* rien n'est encore installé : c'est le rôle du chargeur */
        CHECK(power_on() == &B);
    }

    title("version qui plante au démarrage : la précédente revient après 3 essais");
    factory();
    offer = &B;
    B.crash = true;
    starts = 0;
    CHECK(power_on() == &A);
    CHECK(starts == 1 + 3 + 1);
    CHECK(info.result == FWUP_REFUSED && info.news == 1 && !strcmp(info.result_version, "0.5.0"));
    CHECK(power_on() == &A && info.result == FWUP_REFUSED && info.news == 0);   /* annoncé une seule fois */

    title("interface figée : idem");
    factory();
    offer = &B;
    B.no_ui = true;
    CHECK(power_on() == &A && info.result == FWUP_REFUSED);

    title("liaison tardive : la version a ses 10 s, même au-delà des 90 s");
    factory();
    offer = &B;
    CHECK(power_on() == &B);
    {
        /* redémarrage à l'essai rejoué à la main : liaison à 85 s seulement */
        fwstage_hdr_t h;
        memcpy(&h, qspi + FWSTAGE_HDR_ADDR, sizeof h);
        h.confirmed = 0xFFFFFFFFu;
        memcpy(qspi + FWSTAGE_HDR_ADDR, &h, sizeof h);
        host_app_ram_clear();
        now_ms = 0;
        fwupdate_init();
        CHECK(fwupdate_busy());
        int why = setjmp(where);
        for (uint32_t t = 0; !why && t < 120000; t += 50) {
            now_ms += 50;
            fwupdate_poll(t > 85000);
            fwupdate_ui_alive();
        }
        CHECK(!why && !fwupdate_busy());   /* adoptée, sans redémarrage */
        fwupdate_get(&info);
        CHECK(info.result == FWUP_INSTALLED);
    }

    title("tâche de liaison bloquée : la précédente revient aussi");
    factory();
    offer = &B;
    B.no_poll = true;
    starts = 0;
    CHECK(power_on() == &A && starts == 1 + 3 + 1 && info.result == FWUP_REFUSED);

    title("version sans liaison avec le modem : la précédente revient au bout de 90 s");
    factory();
    offer = &B;
    B.no_link = true;
    starts = 0;
    CHECK(power_on() == &A && starts == 3 && info.result == FWUP_REFUSED);

    title("après un refus, la version corrigée passe");
    offer = &B;
    B.no_link = false;
    CHECK(power_on() == &B && info.result == FWUP_INSTALLED);

    title("B1 tenu à la mise sous tension : retour à la version d'avant, même confirmée");
    button_until = 3000;
    CHECK(power_on() == &B);               /* trop court : rien */
    button_until = 6000;
    CHECK(power_on() == &A);
    CHECK(info.result == FWUP_REFUSED);
    button_until = 6000;
    CHECK(power_on() == &A);               /* une seconde fois : sans effet */

    title("deux mises à jour de suite : la sauvegarde suit");
    factory();
    offer = &B;
    CHECK(power_on() == &B);
    offer = &C;
    C.crash = true;
    CHECK(power_on() == &B);               /* et non A */
    CHECK(info.result == FWUP_REFUSED && !strcmp(info.result_version, "0.6.0"));
    offer = &C;
    C.crash = false;
    CHECK(power_on() == &C && info.result == FWUP_INSTALLED);

    title("envoi interrompu : la sauvegarde d'avant reste, le retour forcé marche encore");
    factory();
    offer = &B;
    CHECK(power_on() == &B);               /* sauvegarde : A */
    host_app_ram_clear();
    fwupdate_init();
    {
        char m[48];
        snprintf(m, sizeof m, "FILE BEGIN %u", C.size);
        fwupdate_message(m);
        fwupdate_data(0, C.data, 960);
        fwupdate_message("FILE ABORT");    /* le navigateur a lâché */
        CHECK(!fwupdate_active() && !fwupdate_busy());
    }
    button_until = 6000;
    CHECK(power_on() == &A);

    title("sauvegarde mal écrite : rien n'est installé, l'envoi suivant passe");
    factory();
    offer = &B;
    CHECK(power_on() == &B);
    host_app_ram_clear();
    fwupdate_init();
    spoil_backup = true;
    send_file(&C, true);
    CHECK(!strcmp(sent, "FILE ERR sauvegarde impossible") && !spoil_backup && !fwupdate_busy());
    CHECK(power_on() == &B);
    offer = &C;
    CHECK(power_on() == &C);
    button_until = 6000;
    CHECK(power_on() == &B);               /* et la sauvegarde a suivi */

    title("sauvegarde abîmée : le retour est refusé sans toucher à l'application");
    factory();
    offer = &B;
    CHECK(power_on() == &B);
    qspi[FWBACKUP_IMG_ADDR + 5000] ^= 0x40;
    int_erases = 0;
    button_until = 6000;
    CHECK(power_on() == &B && int_erases == 0);
    B.crash = true;                        /* même si elle se met à planter */
    CHECK(power_on() == &B && int_erases == 0);
    B.crash = false;

    title("flash interne : un mot mal écrit une fois, la recopie est refaite");
    factory();
    offer = &B;
    spoil_words = 1;
    CHECK(power_on() == &B && spoil_words == 0);

    title("flash interne : un mot toujours mal écrit, aucune image abîmée n'est lancée");
    factory();
    offer = &B;
    spoil_words = 1000;
    expect_dead = true;
    dead = false;
    starts = 0;
    CHECK(power_on() == NULL && dead && starts == 1);   /* seule A a tourné, pour recevoir le fichier */
    expect_dead = false;
    spoil_words = 0;
    CHECK(power_on() == &B);               /* la cellule remarche : l'image en attente s'installe */

    title("image de 1,1 Mo, à cheval sur les deux banques : installée, puis retour forcé");
    factory();
    offer = &D;
    CHECK(power_on() == &D && info.result == FWUP_INSTALLED);
    offer = &B;
    CHECK(power_on() == &B);               /* sauvegarde : D */
    button_until = 6000;
    CHECK(power_on() == &D);
    CHECK(settings_wipes == 0 && sim[0x1C0000] == 0x5A);

    title("B1 tenu 15 s : les réglages sont effacés, en plus du retour à la version d'avant");
    factory();
    offer = &B;
    CHECK(power_on() == &B);
    settings_wipes = 0;
    button_until = 14000;                  /* pas tout à fait : retour seulement */
    CHECK(power_on() == &A && settings_wipes == 0 && sim[0x1DFFFF] == 0x5A);
    button_until = 16000;
    CHECK(power_on() == &A && settings_wipes == 2);
    CHECK(sim[0x1C0000] == 0xFF && sim[0x1FFFFF] == 0xFF);
    factory();                             /* et sans aucune mise à jour reçue : le geste marche aussi */
    settings_wipes = 0;
    button_until = 16000;
    CHECK(power_on() == &A && settings_wipes == 2 && sim[0x1C0000] == 0xFF);

    title("cellule faible : un drapeau d'erreur corrigée traîne à chaque relecture, l'installation aboutit");
    factory();
    offer = &B;
    weak_cell = true;
    CHECK(power_on() == &B && info.result == FWUP_INSTALLED);
    weak_cell = false;

    title("chargeur ancien : pas de redémarrage en boucle, l'utilisateur est prévenu");
    factory();
    offer = &B;
    memset(host_boot, 0, sizeof host_boot);
    B.no_link = true;
    starts = 0;
    CHECK(power_on() == &B && starts == 2 && !info.can_revert && !fwupdate_hold());

    title("fichiers refusés");
    factory();
    host_app_ram_clear();
    fwupdate_message("FILE BEGIN 99");
    CHECK(!strcmp(sent, "FILE ERR taille"));
    fwupdate_message("FILE BEGIN 2000000");
    CHECK(!strcmp(sent, "FILE ERR taille"));
    fwupdate_message("FILE BEGIN 4096");
    CHECK(!strcmp(sent, "FILE GO"));
    fwupdate_message("FILE END 00000000");
    CHECK(!strcmp(sent, "FILE ERR incomplet"));
    fwupdate_message("FILE BEGIN 4096");
    static uint8_t junk[4096];
    memset(junk, 0x5A, sizeof junk);
    fwupdate_data(0, junk, 4096);
    fwupdate_message("FILE END 12345678");
    CHECK(!strcmp(sent, "FILE ERR crc"));
    fwupdate_message("FILE BEGIN 4096");
    fwupdate_data(0, junk, 4096);
    char m[48];
    snprintf(m, sizeof m, "FILE END %08x", bl_crc32(0, junk, 4096));
    fwupdate_message(m);
    CHECK(!strncmp(sent, "FILE ERR pas un", 15));
    CHECK(power_on() == &A && info.result == FWUP_NO_RESULT);

    title("image reçue abîmée en flash externe avant le redémarrage : abandonnée");
    factory();
    {
        fwstage_hdr_t h = {.magic = FWSTAGE_MAGIC, .size = B.size, .crc = bl_crc32(0, B.data, B.size),
                           .state = FWSTAGE_PENDING, .tries = 0xFFFFFFFFu, .confirmed = 0xFFFFFFFFu, .revert = FWREVERT_NONE};
        h.hdr_crc = bl_crc32(0, (const uint8_t *)&h, 12);
        memcpy(qspi + FWSTAGE_HDR_ADDR, &h, sizeof h);
        memcpy(qspi + FWSTAGE_IMG_ADDR, B.data, B.size);
        qspi[FWSTAGE_IMG_ADDR + 100000] ^= 1;
        offer = NULL;
        starts = 0;
        CHECK(power_on() == &A && starts == 1 && info.result == FWUP_NO_RESULT);
    }

    title("coupure de courant à chaque étape : première mise à jour, puis seconde");
    static uint8_t flash_b[FLASH_SIZE], qspi_b[sizeof qspi];   /* radio déjà passée de A à B */
    factory();
    offer = &B;
    CHECK(power_on() == &B);
    memcpy(flash_b, sim, FLASH_SIZE);
    memcpy(qspi_b, qspi, sizeof qspi_b);
    ecc_faults = 0;
    for (int kind = 0; kind < 4; kind++) {
        bool bad = kind & 1, second = kind & 2;
        version_t *from = second ? &B : &A, *to = second ? &C : &B;
        uint32_t n = 0, tried = 0;
        for (uint32_t k = 0; k <= n; k++) {
            if (k && !worth_cutting(k))
                continue;
            factory();
            if (second) {
                memcpy(sim, flash_b, FLASH_SIZE);
                memcpy(qspi, qspi_b, sizeof qspi_b);
            }
            recording = !k;
            to->crash = bad;
            offer = to;
            accepted = false;
            cut_at = k;                    /* 0 : sans coupure, pour compter les opérations */
            rng = k * 2654435761u | 1;
            version_t *v = power_on();
            recording = false;
            if (!k) {
                n = ops;
                CHECK(n < OPS_MAX && v == (bad ? from : to));
                continue;
            }
            /* coupure pendant la réception, ou pendant l'écriture de l'en-tête : rien ne change ;
             * ensuite, la nouvelle version si elle marche, sinon l'ancienne */
            bool done = !strcmp(info.result_version, to == &B ? "0.5.0" : "0.6.0") && accepted;
            if (!v || v != (done && !bad ? to : from)) {
                fails++;
                printf("ÉCHEC : coupure à l'opération %u sur %u, %s\n", k, n, bad ? "version défectueuse" : "bonne version");
            }
            tried++;
        }
        printf("   %s, %s : %u opérations, %u coupures essayées\n", second ? "seconde" : "première",
               bad ? "version qui plante" : "bonne version", n, tried);
    }
    CHECK(ecc_faults == 0);                /* le chargeur n'a jamais relu un mot à moitié écrit */

    title("coupures répétées, au hasard");
    uint32_t seed = 12345;
    for (int i = 0; i < 600; i++) {
        factory();
        B.crash = i & 1;
        offer = &B;
        rng = seed = seed * 1103515245u + 12345u;
        rng |= 1;
        version_t *v = NULL;
        /* plusieurs mises sous tension, chacune coupée, puis une dernière tranquille */
        for (int c = 0; c < 4; c++) {
            ops = 0;
            cut_at = 1 + rnd() % (total_ops / 2);
            v = power_on();
        }
        offer = NULL;
        cut_at = 0;
        v = power_on();
        CHECK(v != NULL);
        if (B.crash)
            CHECK(v == &A);
    }

    CHECK(ecc_faults == 0);

    title("mot illisible dans l'application, sans demande en cours : faute, puis réinstallation");
    factory();
    offer = &B;
    CHECK(power_on() == &B);
    memcpy(flash_b, sim, FLASH_SIZE);
    memcpy(qspi_b, qspi, sizeof qspi_b);
    poison(0x20000 + 64, 32, true);        /* comme après une coupure pendant une réinstallation */
    ops = 0;
    CHECK(power_on() == &B && ecc_faults == 1);
    uint32_t rescue_ops = ops, rescue_cuts = 0;
    for (uint32_t k = 1; k <= rescue_ops; k += k < 40 || k + 40 > rescue_ops ? 1 : 7) {
        /* et la réinstallation elle-même est coupée */
        factory();
        memcpy(sim, flash_b, FLASH_SIZE);
        memcpy(qspi, qspi_b, sizeof qspi_b);
        poison(0x20000 + 64, 32, true);
        cut_at = k;
        rng = k * 2654435761u | 1;
        if (power_on() != &B) {
            fails++;
            printf("ÉCHEC : réinstallation coupée à l'opération %u sur %u\n", k, rescue_ops);
        }
        rescue_cuts++;
    }
    printf("   %u opérations, %u coupures essayées\n", rescue_ops, rescue_cuts);
    ecc_faults = 0;
    factory();
    offer = &B;
    B.crash = true;
    CHECK(power_on() == &A);               /* B refusée */
    poison(0x20000 + 64, 32, true);
    CHECK(power_on() == &A && ecc_faults == 1);

    title("mot illisible au milieu de l'image : vu par le chargeur avant de la lancer, réinstallée");
    ecc_faults = 0;
    factory();
    offer = &B;
    CHECK(power_on() == &B);
    poison(0x20000 + 100000, 32, true);    /* loin du début : seule une relecture complète le voit */
    CHECK(power_on() == &B && ecc_faults == 1);
    CHECK(power_on() == &B && ecc_faults == 1);   /* réparé : plus de faute ensuite */

    printf(fails ? "\n%d échec(s) sur %d contrôles\n" : "\ntout est bon\n", fails, checks);
    return fails != 0;
}
