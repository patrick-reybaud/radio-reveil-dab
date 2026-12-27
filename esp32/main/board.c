/* Codec audio de l'ESP32-Audio-Kit (Everest ES8388, dans le module ESP32-A1S).
 *
 * Le modem ne s'en sert pas pour le son, qui passe par la liaison SPI avec la radio ; depuis sa version
 * 0.18.0 il écoute par ses micros les bips de synchronisation d'une enceinte (micro.c), une seconde à
 * chaque fois, et le rendort aussitôt. À la mise sous tension
 * ses convertisseurs sont déjà coupés, mais sa référence de tension reste en service. On l'éteint,
 * par des écritures prises dans le guide d'Everest (« ES8388 User Guide », §10.5, passage en veille)
 * et dans le pilote d'Espressif repris par BTstack (port/esp32/components/btstack/es8388.c) :
 *     0x02 CHIPPOWER = 0xFF   logique, machines d'états et boucles d'horloge à l'arrêt (es8388_deinit)
 *     0x03 ADCPOWER  = 0xFF   convertisseur d'entrée, entrées ligne et micro coupés (es8388_stop)
 *     0x04 DACPOWER  = 0xC0   convertisseur de sortie et sorties coupés (guide, §10.5)
 *     0x00 CONTROL1  = 0x00   référence de tension coupée : le guide la met en service par 0x05
 * Le registre 0x01, qui commande la polarisation de la partie analogique, n'est pas touché : il
 * garde sa valeur de mise sous tension, faute d'une description sûre de ses bits.
 *
 * Le bus I2C du codec est interne au module : SDA sur IO33, SCL sur IO32, adresse 0x10 (relevé sur
 * les quatre cartes du projet, variante « v1 »). Il est piloté ici à la main, broche par broche :
 * quatre écritures au démarrage ne justifient pas d'installer un pilote, et rien ne peut rester
 * bloqué (aucune attente sans borne, aucune interruption). Les broches de la liaison avec la radio
 * (IO5, IO18, IO19, IO22, IO23) ne sont pas touchées.
 */
#include "board.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_rom_sys.h"

static const char *TAG = "carte";

#define SDA 33
#define SCL 32
#define ADDR 0x10
#define HALF_US 10              /* demi-période : 50 kHz, large pour un tirage interne de 45 kΩ */

static const char *state = "sans réponse";

static void wait(void)
{
    esp_rom_delay_us(HALF_US);
}

/* Lignes à collecteur ouvert : 0 tire à la masse, 1 relâche */
static void sda(int v)
{
    gpio_set_level(SDA, v);
}

static void scl(int v)
{
    gpio_set_level(SCL, v);
    wait();
}

static void start(void)
{
    sda(1);
    scl(1);
    sda(0);
    wait();
    scl(0);
}

static void stop(void)
{
    sda(0);
    scl(1);
    sda(1);
    wait();
}

/* Envoie un octet ; vrai si le codec l'a acquitté */
static bool tx(uint8_t b)
{
    for (int i = 7; i >= 0; i--) {
        sda((b >> i) & 1);
        wait();
        scl(1);
        scl(0);
    }
    sda(1);
    wait();
    scl(1);
    bool ack = gpio_get_level(SDA) == 0;
    scl(0);
    return ack;
}

/* Lit un octet, sans l'acquitter (dernier de la lecture) */
static uint8_t rx(void)
{
    uint8_t b = 0;
    sda(1);
    for (int i = 0; i < 8; i++) {
        wait();
        scl(1);
        b = (uint8_t)(b << 1 | (gpio_get_level(SDA) ? 1 : 0));
        scl(0);
    }
    wait();
    scl(1);         /* pas d'acquittement : SDA reste relâchée */
    scl(0);
    return b;
}

static bool write_reg(uint8_t reg, uint8_t value)
{
    start();
    bool ok = tx(ADDR << 1) && tx(reg) && tx(value);
    stop();
    return ok;
}

static bool read_reg(uint8_t reg, uint8_t *value)
{
    start();
    bool ok = tx(ADDR << 1) && tx(reg);
    stop();
    if (!ok)
        return false;
    start();
    ok = tx((uint8_t)(ADDR << 1 | 1));
    if (ok)
        *value = rx();
    stop();
    return ok;
}

/* Prend les deux lignes du bus ; false s'il est inutilisable. À rendre par bus_close(). */
static bool bus_open(void)
{
    const gpio_config_t io = {.pin_bit_mask = BIT64(SDA) | BIT64(SCL), .mode = GPIO_MODE_INPUT_OUTPUT_OD,
                              .pull_up_en = GPIO_PULLUP_ENABLE};
    gpio_set_level(SDA, 1);
    gpio_set_level(SCL, 1);
    if (gpio_config(&io) != ESP_OK) {
        ESP_LOGW(TAG, "codec : broches IO33 et IO32 refusées");
        return false;
    }
    esp_rom_delay_us(200);
    /* Une ligne tenue à la masse (échange interrompu par un reset) : neuf coups d'horloge la libèrent */
    for (int i = 0; i < 9 && !gpio_get_level(SDA); i++) {
        scl(0);
        scl(1);
    }
    scl(0);
    stop();
    if (!gpio_get_level(SDA) || !gpio_get_level(SCL)) {
        ESP_LOGW(TAG, "codec : bus tenu à la masse (SDA %d, SCL %d), laissé tel quel", gpio_get_level(SDA),
                 gpio_get_level(SCL));
        return false;
    }
    return true;
}

/* Les deux lignes rendues, en entrée, avec leur tirage */
static void bus_close(void)
{
    gpio_set_direction(SDA, GPIO_MODE_INPUT);
    gpio_set_direction(SCL, GPIO_MODE_INPUT);
}

/* Registre 0x01 tel qu'il était avant la première écoute : board_codec_listen() le change, la veille le remet */
static uint8_t ctrl2;
static bool ctrl2_kept;

void board_codec_sleep(void)
{
    if (bus_open()) {
        static const uint8_t seq[][2] = {{0x02, 0xFF}, {0x03, 0xFF}, {0x04, 0xC0}, {0x00, 0x00}};
        bool ok = true, present = false;
        for (unsigned i = 0; i < sizeof seq / sizeof seq[0]; i++) {
            bool w = write_reg(seq[i][0], seq[i][1]);
            present |= w;
            ok &= w;
        }
        if (present && ctrl2_kept)
            ok &= write_reg(0x01, ctrl2);
        uint8_t power = 0, ref = 0xFF;
        if (!present) {
            state = "absent";
            ESP_LOGW(TAG, "codec : rien à l'adresse 0x%02x sur IO33/IO32, laissé tel quel", ADDR);
        } else if (ok && read_reg(0x02, &power) && read_reg(0x00, &ref) && power == 0xFF && ref == 0x00) {
            if (strcmp(state, "en veille"))     /* une fois au journal, pas à chaque écoute */
                ESP_LOGI(TAG, "codec ES8388 mis en veille");
            state = "en veille";
        } else {
            state = "sans réponse";
            ESP_LOGW(TAG, "codec : mise en veille incomplète (registres 0x02 et 0x00 relus 0x%02x, 0x%02x)", power, ref);
        }
    }
    bus_close();
}

/* Entrée du codec en service, pour écouter par les micros de la carte (micro.c) : écritures du pilote
 * d'Espressif repris par BTstack (es8388_init, puis es8388_start pour l'entrée seule). La sortie reste
 * coupée. Le codec est esclave : l'horloge I2S doit déjà tourner.
 *     0x01 CONTROL2    = 0x50   partie analogique alimentée (valeur du pilote ; l'ancienne est gardée)
 *     0x02 CHIPPOWER   = 0x00   logique et horloges en marche
 *     0x08 MASTERMODE  = 0x00   esclave
 *     0x04 DACPOWER    = 0xC0   sortie coupée
 *     0x00 CONTROL1    = 0x12   référence de tension en service, écoute et lecture
 *     0x2B DACCONTROL21 = 0x80  une seule horloge de trame pour l'entrée et la sortie
 *     0x03 ADCPOWER    = 0xFF   entrée coupée pendant qu'on la règle
 *     0x09 ADCCONTROL1 = 0x88   préampli des micros : +24 dB des deux côtés
 *     0x0A ADCCONTROL2 = 0x10   voie gauche sur LINPUT1, voie droite sur RINPUT2 (LINSEL 00, RINSEL 01) : les
 *                               micros sont sur les entrées 1 d'après les schémas de la carte, sur les entrées 2
 *                               sur d'autres ; ainsi une seule écoute entend l'un d'eux dans les deux cas
 *     0x0B ADCCONTROL3 = 0x02
 *     0x0C ADCCONTROL4 = 0x0C   I2S, 16 bits, gauche et droite séparées
 *     0x0D ADCCONTROL5 = 0x02   horloge maître = 256 × la fréquence d'échantillonnage
 *     0x10, 0x11       = 0x00   volume numérique de l'entrée : 0 dB
 *     0x02 CHIPPOWER   = 0xF0 puis 0x00   les machines d'états repartent
 *     0x03 ADCPOWER    = 0x00   entrée et polarisation des micros alimentées */
bool board_codec_listen(void)
{
    bool ok = bus_open();
    if (ok) {
        uint8_t was;
        if (!ctrl2_kept && read_reg(0x01, &was)) {
            ctrl2 = was;
            ctrl2_kept = true;
        }
        const uint8_t seq[][2] = {{0x01, 0x50}, {0x02, 0x00}, {0x08, 0x00}, {0x04, 0xC0}, {0x00, 0x12}, {0x2B, 0x80},
                                  {0x03, 0xFF}, {0x09, 0x88}, {0x0A, 0x10}, {0x0B, 0x02},
                                  {0x0C, 0x0C}, {0x0D, 0x02}, {0x10, 0x00}, {0x11, 0x00}, {0x02, 0xF0}, {0x02, 0x00},
                                  {0x03, 0x00}};
        for (unsigned i = 0; ok && i < sizeof seq / sizeof seq[0]; i++)
            ok = write_reg(seq[i][0], seq[i][1]);
        uint8_t adc = 0xFF;
        ok = ok && read_reg(0x03, &adc) && adc == 0x00;
        if (ok)
            state = "à l'écoute";
        else
            ESP_LOGW(TAG, "codec : l'entrée ne se met pas en service (registre 0x03 relu 0x%02x)", adc);
    }
    bus_close();
    return ok;
}

const char *board_codec_state(void)
{
    return state;
}
