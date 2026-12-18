/* Chargeur de démarrage du radio-réveil (premier secteur de la flash interne, 128 Kio).
 *
 * À chaque démarrage :
 *   1. une image reçue sans fil attend en flash externe (fw_stage.h) : il la vérifie, la recopie
 *      dans la zone de l'application, la relit, puis la marque « installée » ;
 *   2. la version installée ne s'est pas encore confirmée : il compte ce démarrage, et remet la
 *      sauvegarde (la version d'avant) au quatrième ;
 *   3. un retour à la version d'avant est demandé, par l'application ou par le bouton B1 tenu 5 s
 *      à la mise sous tension : il remet la sauvegarde. Tenu 15 s, B1 efface aussi les réglages et
 *      les stations : c'est l'issue si ce sont eux qui empêchent l'application de démarrer ;
 *   4. il arme le chien de garde et lance l'application. Une version qui se bloque, même avant
 *      d'avoir armé le sien, redémarre donc au bout de 32 s, ce qui compte pour un essai.
 *
 * Une coupure de courant ne casse rien : ce secteur n'est jamais réécrit, les images restent en
 * flash externe et la demande en cours n'est effacée qu'une fois satisfaite ; la recopie reprend du
 * début au démarrage suivant. Le premier mot de l'application est écrit en dernier, après relecture
 * du reste : tant que la recopie n'est pas complète et juste, l'application est vue comme absente. Absente, il la réinstalle depuis
 * la flash externe ; faute d'image, il fait clignoter la LED rouge et attend la sonde.
 *
 * Règle à garder : ne jamais relire la zone de l'application entre le début d'une recopie et sa fin.
 * Sur le H7, un mot de flash dont l'écriture ou l'effacement a été coupé ne se relit pas : il lève une
 * faute (erreur ECC double). La demande en cours est donc toujours rejouée avant toute lecture. Si une
 * faute survient malgré tout, HardFault_Handler() redémarre en tenant l'application pour absente.
 *
 * Il tourne sur l'oscillateur interne (64 MHz), sans système, sans écran : la LED verte clignote
 * pendant l'installation, qui dure une quinzaine de secondes.
 *
 * Essai sur Mac, coupures comprises : make -C tests/btmaj.
 */
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include "btlink_proto.h"   /* bl_crc32 */
#include "fw_stage.h"
#include "stm32h747i_discovery.h"
#include "stm32h747i_discovery_qspi.h"
#include "stm32h7xx_hal.h"

#define CHUNK 4096u
#define SECTOR 0x20000u
#define BANK2 0x08100000u
#define FLASHWORD 32u            /* la flash interne s'écrit par mots de 32 octets */
#define BUTTON_REVERT_S 5u       /* B1 tenu à la mise sous tension : retour à la version d'avant */
#define BUTTON_WIPE_S 15u        /* tenu plus longtemps : réglages et stations effacés aussi */
#define SETTINGS_SECTORS {6u, 7u}   /* banque 2 : 0x081C0000 et 0x081E0000 (App/storage) */

const fw_boot_info_t boot_info __attribute__((section(".boot_info"), used)) = {FW_BOOT_MAGIC, FW_BOOT_VERSION};

static uint8_t buf[CHUNK] __attribute__((aligned(32)));

/* Fautes survenues dans le chargeur depuis la mise sous tension. Ces mots de RAM ne sont pas remis à
 * zéro au démarrage : ils survivent à un redémarrage, pas à une coupure. Entre-temps l'application
 * s'est servie de la même mémoire : le second mot, complément du premier, écarte ce qu'elle y laisse. */
#define FAULT_MAGIC 0x45434300u
#define FAULT_MAX 3u
static volatile uint32_t fault_mark[2] __attribute__((section(".noinit")));
static bool app_unreadable;

static unsigned fault_count(void)
{
    return (fault_mark[0] & ~0xFFu) == FAULT_MAGIC && fault_mark[1] == ~fault_mark[0] ? fault_mark[0] & 0xFFu : 0;
}

static void fault_set(unsigned n)
{
    fault_mark[0] = n ? FAULT_MAGIC | n : 0;
    fault_mark[1] = ~fault_mark[0];
}

/* Toute exception du processeur dans le chargeur : compter, redémarrer. Sans cela le gestionnaire par
 * défaut boucle sans fin, et rien ici ne viendrait l'en sortir (le chien de garde n'est armé qu'au
 * lancement de l'application). */
void HardFault_Handler(void)
{
    fault_set(fault_count() + 1);
    NVIC_SystemReset();
    for (;;) {
    }
}
void NMI_Handler(void) { HardFault_Handler(); }
void MemManage_Handler(void) { HardFault_Handler(); }
void BusFault_Handler(void) { HardFault_Handler(); }
void UsageFault_Handler(void) { HardFault_Handler(); }

void SysTick_Handler(void)
{
    HAL_IncTick();
}

static bool qspi_open(void)
{
    BSP_QSPI_Init_t init = {
        .InterfaceMode = BSP_QSPI_QPI_MODE,
        .TransferRate = BSP_QSPI_STR_TRANSFER,   /* le pilote impose le mode double (deux puces) */
    };
    bool ok = BSP_QSPI_Init(0, &init) == BSP_ERROR_NONE;
    /* Le pilote autorise l'interruption QUADSPI sans s'en servir, et le chargeur n'a pas de
     * gestionnaire pour elle */
    HAL_NVIC_DisableIRQ(QUADSPI_IRQn);
    return ok;
}

/* La HAL refuse d'effacer ou d'écrire tant qu'un drapeau d'erreur traîne. Une simple correction ECC
 * pendant une relecture en lève un (SNECCERR) : sans cet effacement, l'écriture du premier mot, qui
 * suit la relecture de toute l'image, échouerait. */
static void flash_clear_errors(void)
{
    __HAL_FLASH_CLEAR_FLAG_BANK1(FLASH_FLAG_ALL_ERRORS_BANK1);
    __HAL_FLASH_CLEAR_FLAG_BANK2(FLASH_FLAG_ALL_ERRORS_BANK2);
}

static bool header_read(uint32_t addr, fwstage_hdr_t *h)
{
    return BSP_QSPI_Read(0, (uint8_t *)h, addr, sizeof *h) == BSP_ERROR_NONE && h->magic == FWSTAGE_MAGIC &&
           h->size >= FW_INFO_OFFSET + sizeof(fw_info_t) && h->size <= FW_APP_MAX &&
           bl_crc32(0, (const uint8_t *)h, 12) == h->hdr_crc;
}

/* L'image en flash externe est-elle entière, et est-ce bien un micrologiciel de la radio ? */
static bool image_ok(uint32_t addr, const fwstage_hdr_t *h)
{
    uint32_t crc = 0;
    for (uint32_t off = 0; off < h->size; off += CHUNK) {
        uint32_t n = h->size - off < CHUNK ? h->size - off : CHUNK;
        if (BSP_QSPI_Read(0, buf, addr + off, n) != BSP_ERROR_NONE)
            return false;
        if (off == 0 && !fw_image_plausible(buf))
            return false;
        crc = bl_crc32(crc, buf, n);
    }
    return crc == h->crc;
}

static bool erase_app(uint32_t size)
{
    for (uint32_t a = FW_APP_BASE; a < FW_APP_BASE + size; a += SECTOR) {
        FLASH_EraseInitTypeDef e = {
            .TypeErase = FLASH_TYPEERASE_SECTORS,
            .Banks = a < BANK2 ? FLASH_BANK_1 : FLASH_BANK_2,
            .Sector = (a - (a < BANK2 ? 0x08000000u : BANK2)) / SECTOR,
            .NbSectors = 1,
            .VoltageRange = FLASH_VOLTAGE_RANGE_3,
        };
        uint32_t err = 0;
        BSP_LED_Toggle(LED1);
        flash_clear_errors();
        if (HAL_FLASHEx_Erase(&e, &err) != HAL_OK)
            return false;
    }
    return true;
}

static bool program(uint32_t off, const uint8_t *word)
{
    flash_clear_errors();
    return HAL_FLASH_Program(FLASH_TYPEPROGRAM_FLASHWORD, FW_APP_BASE + off, (uint32_t)(uintptr_t)word) == HAL_OK;
}

/* Recopie l'image vers la zone de l'application. Le premier mot (pile et point d'entrée) n'est écrit
 * qu'une fois tout le reste relu et vérifié : ni une coupure ni une recopie ratée ne laissent une
 * application en apparence présente. */
static bool copy_image(uint32_t addr, const fwstage_hdr_t *h)
{
    static uint8_t first[FLASHWORD] __attribute__((aligned(32)));
    bool ok = HAL_FLASH_Unlock() == HAL_OK && erase_app(h->size);
    for (uint32_t off = 0; ok && off < h->size; off += CHUNK) {
        uint32_t n = h->size - off < CHUNK ? h->size - off : CHUNK;
        memset(buf, 0xFF, CHUNK);
        ok = BSP_QSPI_Read(0, buf, addr + off, n) == BSP_ERROR_NONE;
        if (off == 0)
            memcpy(first, buf, FLASHWORD);
        for (uint32_t i = off ? 0 : FLASHWORD; ok && i < n; i += FLASHWORD)
            ok = program(off + i, buf + i);
        if ((off / CHUNK) % 8 == 0)
            BSP_LED_Toggle(LED1);
    }
    ok = ok && bl_crc32(bl_crc32(0, first, FLASHWORD), FW_APP_PTR + FLASHWORD, h->size - FLASHWORD) == h->crc;
    ok = ok && program(0, first);     /* l'application n'existe qu'à partir d'ici */
    HAL_FLASH_Lock();
    if (!ok || memcmp(FW_APP_PTR, first, FLASHWORD) != 0)
        return false;
    app_unreadable = false;           /* tout vient d'être réécrit et relu */
    return true;
}

static bool copy_retry(uint32_t addr, const fwstage_hdr_t *h)
{
    for (int attempt = 0; attempt < 3; attempt++)
        if (copy_image(addr, h))
            return true;
    return false;
}

/* Rien n'est effacé tant que l'image à recopier n'a pas été vérifiée */
static bool install(uint32_t addr, const fwstage_hdr_t *h)
{
    return image_ok(addr, h) && copy_retry(addr, h);
}

/* Réécrit les quatre champs d'état de l'en-tête, en une fois. Seuls des bits passent de 1 à 0. */
static void mark(const fwstage_hdr_t *h)
{
    BSP_QSPI_Write(0, (uint8_t *)(uintptr_t)&h->state, FWSTAGE_HDR_ADDR + offsetof(fwstage_hdr_t, state),
                   sizeof *h - offsetof(fwstage_hdr_t, state));
}

static bool app_present(void)
{
    return !app_unreadable && fw_image_plausible(FW_APP_PTR);
}

/* B1 (PC13, actif haut) tenu à la mise sous tension : nombre de secondes, 15 au plus. La LED rouge
 * clignote pendant ce temps, plus vite une fois le premier seuil passé. */
static unsigned button_hold_s(void)
{
    GPIO_InitTypeDef g = {.Pin = GPIO_PIN_13, .Mode = GPIO_MODE_INPUT, .Pull = GPIO_NOPULL};
    __HAL_RCC_GPIOC_CLK_ENABLE();
    HAL_GPIO_Init(GPIOC, &g);
    HAL_Delay(2);
    uint32_t t0 = HAL_GetTick(), held = 0;
    while (held < BUTTON_WIPE_S * 1000u && HAL_GPIO_ReadPin(GPIOC, GPIO_PIN_13) == GPIO_PIN_SET) {
        BSP_LED_Toggle(LED3);
        HAL_Delay(held < BUTTON_REVERT_S * 1000u ? 100 : 40);
        held = HAL_GetTick() - t0;
    }
    return held / 1000u;
}

/* Efface les réglages et les stations : l'application repart de ses valeurs d'origine */
static void wipe_settings(void)
{
    static const uint32_t sectors[] = SETTINGS_SECTORS;
    if (HAL_FLASH_Unlock() != HAL_OK)
        return;
    for (unsigned i = 0; i < sizeof sectors / sizeof sectors[0]; i++) {
        FLASH_EraseInitTypeDef e = {
            .TypeErase = FLASH_TYPEERASE_SECTORS,
            .Banks = FLASH_BANK_2,
            .Sector = sectors[i],
            .NbSectors = 1,
            .VoltageRange = FLASH_VOLTAGE_RANGE_3,
        };
        uint32_t err = 0;
        flash_clear_errors();
        HAL_FLASHEx_Erase(&e, &err);
    }
    HAL_FLASH_Lock();
}

/* Relit toute l'image installée avant de la lancer. Un mot devenu illisible lèverait une faute dans
 * l'application, à chaque démarrage et sans issue ; prise ici, elle mène à une réinstallation. */
static void scrub(uint32_t size)
{
    volatile uint32_t sum = 0;
    const uint32_t *w = (const uint32_t *)(uintptr_t)FW_APP_PTR;
    for (uint32_t i = 0; i < size / 4; i++)
        sum += w[i];
    (void)sum;
}

static void start_app(void)
{
    /* Même réglage que power_init() : 32 s. Il s'arrête à chaque reset : jamais actif ici. */
    IWDG_HandleTypeDef dog = {.Instance = IWDG1};
    dog.Init.Prescaler = IWDG_PRESCALER_256;
    dog.Init.Reload = 4095;
    dog.Init.Window = IWDG_WINDOW_DISABLE;
    HAL_IWDG_Init(&dog);
    BSP_QSPI_DeInit(0);
    fault_set(0);
#ifdef BOOT_HOST_TEST
    test_start_app();
#else
    const uint32_t *vectors = (const uint32_t *)FW_APP_BASE;
    HAL_DeInit();
    SysTick->CTRL = 0;
    SysTick->LOAD = 0;
    SysTick->VAL = 0;
    for (unsigned i = 0; i < 8; i++) {
        NVIC->ICER[i] = 0xFFFFFFFFu;
        NVIC->ICPR[i] = 0xFFFFFFFFu;
    }
    SCB->VTOR = FW_APP_BASE;
    /* Pile et point d'entrée de l'application, pris dans des registres : la pile change ici */
    uint32_t sp = vectors[0], pc = vectors[1];
    __asm volatile("msr msp, %0\n"
                   "bx %1\n"
                   :
                   : "r"(sp), "r"(pc));
#endif
    for (;;) {
    }
}

int main(void)
{
    HAL_Init();
    BSP_LED_Init(LED1);
    BSP_LED_Init(LED3);

    /* Une faute au démarrage précédent : la zone de l'application ne se relit pas */
    app_unreadable = fault_count() > 0;
    while (fault_count() > FAULT_MAX) {      /* rien n'y fait : il faut la sonde */
        BSP_LED_Toggle(LED3);
        HAL_Delay(600);
    }

    unsigned held = button_hold_s();
    if (held >= BUTTON_WIPE_S)
        wipe_settings();

    fwstage_hdr_t h, b;          /* image reçue, sauvegarde */
    bool qspi = qspi_open();
    bool staged = qspi && header_read(FWSTAGE_HDR_ADDR, &h);
    bool backup = qspi && header_read(FWBACKUP_HDR_ADDR, &b);

    if (staged && h.state != FWSTAGE_DONE) {
        if (!image_ok(FWSTAGE_IMG_ADDR, &h)) {
            /* image abîmée, refusée avant tout effacement : l'abandonner, sans mettre à l'essai la
             * version en place */
            h.state = FWSTAGE_DONE;
            h.confirmed = FWSTAGE_CONFIRMED;
            mark(&h);
        } else if (copy_retry(FWSTAGE_IMG_ADDR, &h)) {
            h.state = FWSTAGE_DONE;
            mark(&h);
        }
    }
    if (staged && fwstage_on_trial(&h)) {
        if (fwstage_tries_used(&h) < FWSTAGE_TRIES) {
            h.tries <<= 1;
            mark(&h);
        } else if (backup) {
            h.revert = FWREVERT_REQUESTED;
            mark(&h);
        }
    }
    if (staged && backup && h.state == FWSTAGE_DONE) {
        if (h.revert == FWREVERT_NONE && held >= BUTTON_REVERT_S) {
            h.revert = FWREVERT_REQUESTED;
            mark(&h);
        }
        if (fwstage_revert_asked(&h) && install(FWBACKUP_IMG_ADDR, &b)) {
            h.revert = FWREVERT_DONE;
            mark(&h);
        }
    }
    if (!app_present()) {
        /* recopie impossible ci-dessus, ou application effacée : remettre ce qu'on a */
        if (staged && h.revert != FWREVERT_DONE && install(FWSTAGE_IMG_ADDR, &h)) {
            h.state = FWSTAGE_DONE;
            mark(&h);
        } else if (backup && install(FWBACKUP_IMG_ADDR, &b) && staged) {
            h.state = FWSTAGE_DONE;
            h.revert = FWREVERT_DONE;
            mark(&h);
        }
    }

    /* Plus rien à réinstaller : si l'application passait pour illisible, tenter quand même de la
     * lire. Une faute passagère ne doit pas condamner le poste ; le compteur borne les récidives. */
    app_unreadable = false;
    if (app_present()) {
        /* Image décrite par un en-tête : celle reçue sans fil, ou la sauvegarde remise à sa place.
         * Une application flashée par câble n'est pas décrite : rien à relire de plus. */
        if (staged && h.state == FWSTAGE_DONE)
            scrub(h.revert == FWREVERT_DONE ? (backup ? b.size : 0) : h.size);
        start_app();
    }
    for (;;) {   /* rien à lancer : il faut la sonde */
        BSP_LED_Toggle(LED3);
        HAL_Delay(150);
    }
}
