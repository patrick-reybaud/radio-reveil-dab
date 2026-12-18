/* Mise en sommeil du circuit Ethernet (firmware/App/power/ethphy.c) : le vrai code, face à un
 * LAN8742A simulé au bout de son bus de gestion. Le circuit simulé suit les trames au bit près
 * (préambule de 32 bits à 1, départ, opération, adresses, retournement, données) et ne répond qu'à
 * son adresse. Une faute du maître (donnée qui change horloge haute, trame mal formée) fait échouer
 * l'essai.
 *
 *   make -C tests/ethernet        (V=1 : traces)
 */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "ethphy.h"
#include "stm32h7xx_hal.h"

int verbose;
static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); } } while (0)

GPIO_TypeDef gpio_a, gpio_c;

/* ---------------------------------------------------------------- le bus et le circuit simulés */

static bool m_mdio = true, m_mdc;           /* ce que le processeur impose (MDIO : false = tirée à 0) */
static bool p_mdio = true;                  /* ce que le circuit impose sur MDIO */
static int mdio_mode = -1, mdc_mode = -1, mdio_pull = -1;
static bool mdc_wired = true;               /* pont SB8 fermé : PC1 arrive bien au circuit */
static int phy_addr;
static uint16_t regs[32];
static int reads, writes, protocol_errors, ones, edges;
int freeze_control;                         /* circuit défectueux : son registre 0 ne prend pas l'écriture */

static enum { PREAMBLE, HEAD, TURN, DATA_IN, DATA_OUT, DONE } phase;
static uint32_t shift;
static int bits;
static bool is_read, addressed;
static uint8_t reg;

static bool bus(void) { return m_mdio && p_mdio; }

static void rising(void)
{
    bool d = bus();
    edges++;
    switch (phase) {
    case PREAMBLE:
        if (d) {
            ones++;
        } else if (ones >= 32) {            /* premier bit du départ « 01 » */
            phase = HEAD;
            shift = 0;
            bits = 1;
        } else {
            ones = 0;                       /* préambule trop court : la trame sera ignorée */
        }
        break;
    case HEAD:
        shift = shift << 1 | (d ? 1 : 0);
        if (++bits == 14) {                 /* 01, opération, 5 bits d'adresse, 5 bits de registre */
            int start = (int)(shift >> 12) & 3, op = (int)(shift >> 10) & 3;
            if (start != 1 || (op != 1 && op != 2))
                protocol_errors++;
            is_read = op == 2;
            addressed = (int)((shift >> 5) & 31) == phy_addr;
            reg = (uint8_t)(shift & 31);
            phase = TURN;
            bits = 0;
        }
        break;
    case TURN:
        /* écriture : le maître envoie « 10 » ; lecture : il relâche, et le circuit tire le second bit à 0 */
        if (!is_read && ((bits == 0 && !d) || (bits == 1 && d)))
            protocol_errors++;
        if (++bits == 2) {
            phase = is_read ? DATA_OUT : DATA_IN;
            bits = 0;
            shift = 0;
        }
        break;
    case DATA_IN:
        shift = shift << 1 | (d ? 1 : 0);
        if (++bits == 16) {
            if (addressed) {
                if (!(freeze_control && reg == 0))
                    regs[reg] = (uint16_t)shift;
                writes++;
            }
            phase = DONE;
        }
        break;
    case DATA_OUT:
        if (++bits == 16) {
            if (addressed)
                reads++;
            phase = DONE;
        }
        break;
    case DONE:
        break;
    }
}

/* Après le front montant, le circuit pose ce qu'il a à dire pour le bit suivant */
static void after_rising(void)
{
    p_mdio = true;
    if (!is_read || !addressed)
        return;
    if (phase == TURN && bits == 1)
        p_mdio = false;                                 /* second bit de retournement : 0 */
    else if (phase == DATA_OUT && bits < 16)
        p_mdio = (regs[reg] >> (15 - bits)) & 1;
}

static void falling(void)
{
    if (phase == DONE) {                                /* trame finie : prêt pour la suivante */
        phase = PREAMBLE;
        ones = 0;
        p_mdio = true;
    }
}

void HAL_GPIO_Init(GPIO_TypeDef *port, GPIO_InitTypeDef *init)
{
    if (port == GPIOA && init->Pin == GPIO_PIN_2) {
        mdio_mode = (int)init->Mode;
        mdio_pull = (int)init->Pull;
        if (init->Mode == GPIO_MODE_INPUT || init->Mode == GPIO_MODE_ANALOG)
            m_mdio = true;
    } else if (port == GPIOC && init->Pin == GPIO_PIN_1) {
        mdc_mode = (int)init->Mode;
    } else {
        protocol_errors++;                              /* aucune autre broche ne doit être touchée */
    }
}

void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint16_t pin, GPIO_PinState s)
{
    if (port == GPIOA && pin == GPIO_PIN_2) {
        /* le circuit lit au front montant : la donnée ne change qu'horloge basse */
        if (m_mdc && m_mdio != (s == GPIO_PIN_SET) && mdio_mode == GPIO_MODE_OUTPUT_OD)
            protocol_errors++;
        m_mdio = s == GPIO_PIN_SET;
    } else if (port == GPIOC && pin == GPIO_PIN_1) {
        bool was = m_mdc;
        m_mdc = s == GPIO_PIN_SET;
        if (!mdc_wired || mdc_mode != GPIO_MODE_OUTPUT_PP)
            return;
        if (!was && m_mdc) {
            rising();
            after_rising();
        } else if (was && !m_mdc) {
            falling();
        }
    } else {
        protocol_errors++;
    }
}

GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *port, uint16_t pin)
{
    (void)port;
    (void)pin;
    return bus() ? GPIO_PIN_SET : GPIO_PIN_RESET;
}

static void power_on(int addr, bool wired)
{
    memset(regs, 0, sizeof regs);
    regs[0] = 0x3100;                       /* à la mise sous tension : négociation automatique, 100 Mbit/s */
    regs[2] = 0x0007;
    regs[3] = 0xC131;
    phy_addr = addr;
    mdc_wired = wired;
    m_mdio = p_mdio = true;
    m_mdc = false;
    mdio_mode = mdc_mode = mdio_pull = -1;
    phase = PREAMBLE;
    ones = reads = writes = protocol_errors = edges = 0;
}

int main(int argc, char **argv)
{
    (void)argv;
    verbose = argc > 1;

    printf("— circuit à l'adresse 0 : identifié, mis en sommeil, relu\n");
    power_on(0, true);
    CHECK(ethphy_sleep());
    CHECK(regs[0] == 0x0800 && writes == 1 && reads == 3 && protocol_errors == 0);
    CHECK(!strcmp(ethphy_state(), "éteint"));
    /* après coup : MDIO rendue avec son tirage, MDC tenue à 0 */
    CHECK(mdio_mode == GPIO_MODE_INPUT && mdio_pull == GPIO_PULLUP && mdc_mode == GPIO_MODE_OUTPUT_PP && !m_mdc);
    /* trois lectures (63 coups d'horloge et un de repos) et une écriture (64 et un de repos) */
    CHECK(edges == 3 * 64 + 65);
    if (verbose)
        printf("  %d fronts d'horloge en tout\n", edges);

    printf("— circuit à l'adresse 1 : trouvé aussi\n");
    power_on(1, true);
    CHECK(ethphy_sleep());
    CHECK(regs[0] == 0x0800 && writes == 1 && protocol_errors == 0);

    printf("— carte aux ponts d'origine (l'horloge n'arrive pas au circuit) : laissé tel quel, PC1 rendue\n");
    power_on(0, false);
    CHECK(!ethphy_sleep());
    CHECK(regs[0] == 0x3100 && writes == 0 && reads == 0);
    CHECK(!strcmp(ethphy_state(), "sans réponse"));
    CHECK(mdc_mode == GPIO_MODE_ANALOG && mdio_mode == GPIO_MODE_INPUT);

    printf("— circuit qui ne garde pas l'ordre : « sans réponse », pas de faux succès\n");
    power_on(0, true);
    phy_addr = 0;
    {
        /* un circuit dont le registre 0 reste figé : on écrit, mais la relecture ne montre pas le bit */
        freeze_control = 1;
        CHECK(!ethphy_sleep());
        CHECK(!strcmp(ethphy_state(), "sans réponse"));
        freeze_control = 0;
    }

    if (fails)
        printf("ethernet : %d échec(s) sur %d contrôles\n", fails, checks);
    else
        printf("ethernet : tout passe (%d contrôles)\n", checks);
    return fails != 0;
}
