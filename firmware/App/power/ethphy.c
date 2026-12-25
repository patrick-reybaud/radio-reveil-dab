/* Circuit Ethernet de la Discovery (Microchip LAN8742A, U18).
 *
 * Le poste n'a pas d'Ethernet, mais le circuit est alimenté, cherche un correspondant et fournit en
 * permanence une horloge de 50 MHz à la broche PA1. Sa fiche (DS00001989A, §3.8.3.1 et tableau 5-5)
 * donne 3,2 mA en « general power-down », où tout s'arrête sauf son bus de gestion, horloge de
 * 50 MHz comprise, contre 31 mA tenu en reset et 34 à 59 mA en service. L'ordre est le bit 11 de
 * son registre 0, écrit par son bus de gestion (MDIO sur PA2, horloge MDC sur PC1).
 *
 * Sur la carte telle que ST la livre, PC1 va au microphone et non à MDC (UM2411, §6.7 : pont SB21
 * fermé, SB8 ouvert) : le circuit n'entend alors rien, et on le laisse. Les cartes du poste ont
 * leurs ponts déplacés (SB8 fermé, SB21 ouvert).
 *
 * Le bus est piloté à la main, trois échanges au démarrage : cela évite d'allumer le contrôleur
 * Ethernet du processeur pour si peu. Trames de la clause 22 d'IEEE 802.3 (fiche, figures 3-5 et
 * 3-6) : 32 bits à 1, 01, l'opération (10 lire, 01 écrire), l'adresse du circuit, celle du
 * registre, deux bits de retournement, 16 bits de données ; le circuit lit MDIO au front montant de
 * MDC. Essai sur Mac face à un circuit simulé : make -C tests/ethernet.
 */
#include "ethphy.h"

#include "log.h"
#include "stm32h7xx_hal.h"

#define MDIO_PORT GPIOA
#define MDIO_PIN GPIO_PIN_2
#define MDC_PORT GPIOC
#define MDC_PIN GPIO_PIN_1

#define REG_CONTROL 0
#define REG_ID1 2
#define REG_ID2 3
#define CONTROL_POWER_DOWN 0x0800u

static const char *state = "sans réponse";

/* Demi-période de l'horloge du bus. La fiche demande 160 ns entre deux fronts et 400 ns par
 * période ; ces 300 tours font plusieurs microsecondes, que le cœur tourne à 200 ou à 400 MHz : de
 * quoi laisser remonter la ligne MDIO même avec le seul tirage interne du processeur. */
static void wait(void)
{
    for (volatile uint32_t i = 0; i < 300u; i++) {
    }
}

static void mdc(int level)
{
    HAL_GPIO_WritePin(MDC_PORT, MDC_PIN, level ? GPIO_PIN_SET : GPIO_PIN_RESET);
    wait();
}

/* MDIO est à collecteur ouvert : 0 tire à la masse, 1 relâche la ligne. Un bit émis : posé horloge
 * basse, lu par le circuit au front montant. */
static void put(int bit)
{
    HAL_GPIO_WritePin(MDIO_PORT, MDIO_PIN, bit ? GPIO_PIN_SET : GPIO_PIN_RESET);
    wait();
    mdc(1);
    mdc(0);
}

/* Un bit reçu : le circuit le pose après le front montant, on le lit une fois l'horloge redescendue */
static int get(void)
{
    wait();
    mdc(1);
    mdc(0);
    return HAL_GPIO_ReadPin(MDIO_PORT, MDIO_PIN) == GPIO_PIN_SET;
}

static void header(bool read, uint8_t phy, uint8_t reg)
{
    for (int i = 0; i < 32; i++)
        put(1);
    put(0);
    put(1);
    put(read);
    put(!read);
    for (int i = 4; i >= 0; i--)
        put((phy >> i) & 1);
    for (int i = 4; i >= 0; i--)
        put((reg >> i) & 1);
}

/* Lit un registre. Faux si aucun circuit n'a répondu à cette adresse.
 * Retournement : la ligne est rendue pendant le premier bit, et le circuit tire le second à 0. Comme
 * get() lit après son coup d'horloge, le premier appel donne déjà ce second bit : il n'y a qu'un
 * coup d'horloge avant les seize bits de données. */
static bool read_reg(uint8_t phy, uint8_t reg, uint16_t *value)
{
    header(true, phy, reg);
    HAL_GPIO_WritePin(MDIO_PORT, MDIO_PIN, GPIO_PIN_SET);   /* la ligne est rendue au circuit */
    bool answered = get() == 0;
    uint16_t v = 0;
    for (int i = 0; i < 16; i++)
        v = (uint16_t)(v << 1 | get());
    get();      /* un coup d'horloge de repos */
    *value = v;
    return answered;
}

static void write_reg(uint8_t phy, uint8_t reg, uint16_t value)
{
    header(false, phy, reg);
    put(1);
    put(0);
    for (int i = 15; i >= 0; i--)
        put((value >> i) & 1);
    HAL_GPIO_WritePin(MDIO_PORT, MDIO_PIN, GPIO_PIN_SET);
    get();
}

bool ethphy_sleep(void)
{
    GPIO_InitTypeDef g = {0};
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    HAL_GPIO_WritePin(MDIO_PORT, MDIO_PIN, GPIO_PIN_SET);
    HAL_GPIO_WritePin(MDC_PORT, MDC_PIN, GPIO_PIN_RESET);
    g.Speed = GPIO_SPEED_FREQ_LOW;
    g.Pin = MDIO_PIN;
    g.Mode = GPIO_MODE_OUTPUT_OD;
    g.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(MDIO_PORT, &g);
    g.Pin = MDC_PIN;
    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(MDC_PORT, &g);
    wait();

    /* Le circuit n'a qu'une broche d'adresse : 0 ou 1 */
    int phy = -1;
    uint16_t id1 = 0, id2 = 0, control = 0;
    for (uint8_t a = 0; a < 2 && phy < 0; a++)
        if (read_reg(a, REG_ID1, &id1) && id1 != 0xFFFFu && id1 != 0)
            phy = a;
    bool asleep = false;
    if (phy < 0) {
        LOGW("eth", "circuit Ethernet muet : ponts SB8 et SB21 d'origine ? laissé tel quel");
    } else {
        read_reg((uint8_t)phy, REG_ID2, &id2);
        write_reg((uint8_t)phy, REG_CONTROL, CONTROL_POWER_DOWN);
        asleep = read_reg((uint8_t)phy, REG_CONTROL, &control) && (control & CONTROL_POWER_DOWN);
        LOG("eth", "circuit %04X %04X à l'adresse %d : %s", id1, id2, phy,
            asleep ? "mis en sommeil" : "n'a pas confirmé son sommeil");
    }

    /* MDIO rendue, avec son tirage. MDC reste tenue à 0 quand le circuit est là : une entrée
     * d'horloge laissée en l'air pourrait lui faire lire des trames. Circuit muet : PC1 est rendue
     * aussi, elle mène peut-être encore au microphone. */
    g.Pin = MDIO_PIN;
    g.Mode = GPIO_MODE_INPUT;
    g.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(MDIO_PORT, &g);
    if (phy < 0) {
        g.Pin = MDC_PIN;
        g.Mode = GPIO_MODE_ANALOG;
        g.Pull = GPIO_NOPULL;
        HAL_GPIO_Init(MDC_PORT, &g);
    }
    state = asleep ? "éteint" : "sans réponse";
    return asleep;
}

const char *ethphy_state(void)
{
    return state;
}
