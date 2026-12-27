/* Mise en veille du codec de l'Audio Kit (esp32/main/board.c) : le vrai code, face à un codec ES8388
 * simulé au bout d'un bus I2C simulé. Le codec suit le protocole au front près : départ, arrêt,
 * adresse, acquittements, écriture d'un registre, lecture d'un registre. Une faute de séquence du
 * maître (donnée qui change horloge haute, acquittement non lu…) fait échouer l'essai.
 *
 *   make -C tests/codec        (V=1 : traces)
 */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "driver/gpio.h"
#include "esp_rom_sys.h"

int verbose;
static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); } } while (0)

#define SDA 33
#define SCL 32

/* ---------------------------------------------------------------- le bus et le codec simulés */

static bool m_sda = true, m_scl = true;     /* ce que le maître impose : false = tiré à la masse */
static bool s_sda = true;                   /* ce que le codec impose sur SDA */
static bool configured, od_mode, released;  /* broches configurées en collecteur ouvert, puis rendues */
static bool stuck_sda, present = true;
static uint8_t addr7 = 0x10;
static uint8_t regs[256];
static int writes, reads, starts, stops, protocol_errors;
static uint32_t elapsed_us, min_gap_us = 1000000, last_edge_us;

static enum { IDLE, ADDR, REG, DATA, READ, IGNORE } phase;
static int bit;             /* bits reçus ou émis dans l'octet en cours */
static uint8_t shift, reg_ptr;
static bool rw_read, ack_pending, expect_master_ack, reg_set;

static bool bus_sda(void) { return m_sda && s_sda && !stuck_sda; }

static void edge(bool old_sda, bool old_scl)
{
    bool sda = bus_sda(), scl = m_scl;
    if (old_scl && scl && old_sda != sda) {
        /* SDA change, horloge haute : départ ou arrêt. Au milieu d'un octet émis par le codec, ce
         * serait une faute du maître. */
        if (!sda) {
            starts++;
            phase = ADDR;
            bit = 0;
            shift = 0;
            ack_pending = expect_master_ack = false;
            s_sda = true;
        } else {
            stops++;
            phase = IDLE;
            s_sda = true;
        }
        return;
    }
    if (!old_scl && scl) {
        /* front montant : le récepteur lit SDA */
        if (elapsed_us - last_edge_us < min_gap_us)
            min_gap_us = elapsed_us - last_edge_us;
        if (phase == IDLE || phase == IGNORE)
            return;
        if (ack_pending)
            return;                                 /* le maître lit notre acquittement */
        if (expect_master_ack) {
            /* fin d'un octet lu : le maître acquitte (SDA bas) pour en demander un autre, ou non */
            expect_master_ack = false;
            phase = sda ? IGNORE : READ;
            bit = 0;
            return;
        }
        if (phase == READ)
            return;                                 /* c'est nous qui émettons */
        shift = (uint8_t)(shift << 1 | (sda ? 1 : 0));
        bit++;
    } else if (old_scl && !scl) {
        /* front descendant : celui qui émet prépare le bit suivant */
        last_edge_us = elapsed_us;
        if (phase == IDLE || phase == IGNORE)
            return;
        if (ack_pending) {
            ack_pending = false;
            s_sda = true;
            if (phase == READ) {                    /* adresse en lecture acquittée : premier bit */
                shift = regs[reg_ptr];
                reads++;
                bit = 0;
                s_sda = shift & 0x80;
            }
            return;
        }
        if (phase == READ) {
            bit++;
            if (bit < 8) {
                s_sda = (shift << bit) & 0x80;
            } else {
                s_sda = true;                       /* on relâche : au maître d'acquitter ou non */
                expect_master_ack = true;
                reg_ptr++;
            }
            return;
        }
        if (bit == 8) {
            bit = 0;
            if (phase == ADDR) {
                rw_read = shift & 1;
                if (!present || (shift >> 1) != addr7) {
                    phase = IGNORE;
                    return;
                }
                if (rw_read && !reg_set)
                    protocol_errors++;              /* lecture sans avoir désigné de registre */
                phase = rw_read ? READ : REG;
            } else if (phase == REG) {
                reg_ptr = shift;
                reg_set = true;
                phase = DATA;
            } else if (phase == DATA) {
                regs[reg_ptr++] = shift;
                writes++;
            }
            shift = 0;
            ack_pending = true;
            s_sda = false;                          /* acquittement */
        }
    }
}

esp_err_t gpio_config(const gpio_config_t *c)
{
    configured = c->pin_bit_mask == (BIT64(SDA) | BIT64(SCL));
    od_mode = c->mode == GPIO_MODE_INPUT_OUTPUT_OD && c->pull_up_en == GPIO_PULLUP_ENABLE;
    return ESP_OK;
}

esp_err_t gpio_set_level(int pin, uint32_t level)
{
    bool old_sda = bus_sda(), old_scl = m_scl;
    if (pin == SDA)
        m_sda = level;
    else if (pin == SCL)
        m_scl = level;
    else
        protocol_errors++;                          /* aucune autre broche ne doit bouger */
    if (configured)
        edge(old_sda, old_scl);
    return ESP_OK;
}

int gpio_get_level(int pin)
{
    return pin == SDA ? bus_sda() : m_scl;
}

esp_err_t gpio_set_direction(int pin, gpio_mode_t mode)
{
    bool old_sda = bus_sda(), old_scl = m_scl;
    if (mode == GPIO_MODE_INPUT) {                  /* broche rendue : elle remonte */
        if (pin == SDA)
            m_sda = true;
        else
            m_scl = true;
        released = true;
        edge(old_sda, old_scl);
    }
    return ESP_OK;
}

void esp_rom_delay_us(uint32_t us) { elapsed_us += us; }

static void power_on(void)
{
    memset(regs, 0, sizeof regs);
    /* valeurs à la mise sous tension, d'après la fiche du codec : convertisseurs coupés, référence en service */
    regs[0x00] = 0x06; regs[0x01] = 0x5C; regs[0x02] = 0xC3; regs[0x03] = 0xFC; regs[0x04] = 0xC0;
    m_sda = m_scl = s_sda = true;
    configured = od_mode = released = stuck_sda = reg_set = false;
    present = true;
    addr7 = 0x10;
    phase = IDLE;
    writes = reads = starts = stops = protocol_errors = 0;
    elapsed_us = last_edge_us = 0;
    min_gap_us = 1000000;
}

int main(int argc, char **argv)
{
    (void)argv;
    verbose = argc > 1;

    printf("— codec présent : quatre écritures, deux relectures, « en veille »\n");
    power_on();
    board_codec_sleep();
    CHECK(configured && od_mode);
    CHECK(writes == 4 && reads == 2 && protocol_errors == 0);
    CHECK(regs[0x02] == 0xFF && regs[0x03] == 0xFF && regs[0x04] == 0xC0 && regs[0x00] == 0x00);
    CHECK(regs[0x01] == 0x5C);                          /* le registre de la polarisation n'est pas touché */
    CHECK(!strcmp(board_codec_state(), "en veille"));
    /* quatre écritures et deux lectures en deux temps : huit échanges, tous refermés ; un arrêt de
     * plus, celui qui remet le bus au repos avant de commencer */
    CHECK(starts == 8 && stops == 9);
    CHECK(released && m_sda && m_scl && phase == IDLE); /* bus rendu au repos */
    CHECK(min_gap_us >= 5);                             /* horloge à 100 kHz au plus */
    CHECK(elapsed_us < 50000);                          /* moins de 50 ms au démarrage du modem */
    if (verbose)
        printf("  %d départs, %d arrêts, %u µs en tout, demi-période la plus courte %u µs\n", starts, stops,
               elapsed_us, min_gap_us);

    printf("— aucun codec à cette adresse : « absent », rien d'écrit, bus rendu\n");
    power_on();
    addr7 = 0x1A;                   /* l'autre variante du module (AC101) : pas notre affaire */
    board_codec_sleep();
    CHECK(writes == 0 && reads == 0 && !strcmp(board_codec_state(), "absent"));
    CHECK(regs[0x02] == 0xC3 && released && m_sda && m_scl);
    CHECK(elapsed_us < 50000);

    printf("— ligne SDA tenue à la masse : on n'insiste pas, le modem démarre\n");
    power_on();
    stuck_sda = true;
    board_codec_sleep();
    CHECK(writes == 0 && released && m_scl);
    CHECK(strcmp(board_codec_state(), "en veille") != 0);
    CHECK(elapsed_us < 50000);

    printf("— écoute par les micros (module 0.18.0) : l'entrée seule en service, puis la veille comme avant\n");
    power_on();
    board_codec_sleep();
    elapsed_us = 0;
    CHECK(board_codec_listen() && protocol_errors == 0 && !strcmp(board_codec_state(), "à l'écoute"));
    /* logique et référence en marche, esclave, sortie coupée, entrée et polarisation des micros alimentées */
    CHECK(regs[0x02] == 0x00 && regs[0x00] == 0x12 && regs[0x08] == 0x00 && regs[0x04] == 0xC0 && regs[0x03] == 0x00);
    /* +24 dB, voie gauche sur l'entrée 1, voie droite sur l'entrée 2, I2S 16 bits, horloge maître à 256 fois la
     * fréquence, volume 0 dB */
    CHECK(regs[0x09] == 0x88 && regs[0x0A] == 0x10 && regs[0x0C] == 0x0C && regs[0x0D] == 0x02 && regs[0x10] == 0x00 && regs[0x11] == 0x00);
    CHECK(regs[0x01] == 0x50 && regs[0x2B] == 0x80);
    CHECK(released && m_sda && m_scl && phase == IDLE && min_gap_us >= 5);
    CHECK(elapsed_us < 50000);                          /* moins de 50 ms avant de pouvoir écouter */
    board_codec_sleep();
    CHECK(regs[0x02] == 0xFF && regs[0x03] == 0xFF && regs[0x04] == 0xC0 && regs[0x00] == 0x00);
    CHECK(regs[0x01] == 0x5C);                          /* la polarisation retrouve sa valeur d'avant l'écoute */
    CHECK(!strcmp(board_codec_state(), "en veille") && released && protocol_errors == 0);
    /* une seconde écoute : la même chose, et la polarisation d'avant la première revient encore */
    CHECK(board_codec_listen() && regs[0x0A] == 0x10 && regs[0x03] == 0x00 && regs[0x01] == 0x50);
    board_codec_sleep();
    CHECK(regs[0x01] == 0x5C && regs[0x03] == 0xFF);
    /* pas de codec, ou bus tenu : refusé, sans rien écrire, bus rendu */
    power_on();
    addr7 = 0x1A;
    CHECK(!board_codec_listen() && writes == 0 && released && m_sda && m_scl);
    power_on();
    stuck_sda = true;
    CHECK(!board_codec_listen() && writes == 0 && released && m_scl);

    if (fails)
        printf("codec : %d échec(s) sur %d contrôles\n", fails, checks);
    else
        printf("codec : tout passe (%d contrôles)\n", checks);
    return fails != 0;
}
