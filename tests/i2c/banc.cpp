/* Le bus I2C du tactile et du codec, sur Mac : les vraies fonctions du pilote de ST (HAL_I2C_Mem_Read et ce
 * qu'elle appelle) et le vrai i2c_bus.c, face à un périphérique I2C et à un composant simulés d'après le
 * manuel du processeur (RM0399, chapitre I2C). Le tactile est lu comme par le pilote de ST : un octet (y
 * a-t-il un doigt ?), puis quatre (où ?). À un instant choisi, une autre tâche prend la main 41 ms, le temps
 * que mettait le calcul des bips ; le bus, lui, continue tout seul.   make -C tests/i2c */
#include "stm32h747i_discovery_bus.h"

#include <cstdarg>
#include <cstdlib>
#include <initializer_list>
#include <cstring>

#include "FreeRTOS.h"

#include "hal_i2c_extrait.inc"
#include "../../firmware/App/drivers/i2c_bus.c"
#include "../../firmware/Drivers/BSP/Components/ft6x06/ft6x06_reg.c"
#include "../../firmware/Drivers/BSP/Components/ft6x06/ft6x06.c"
#include "../../firmware/App/drivers/touch.c"

I2C_TypeDef i2c4_regs;
GPIO_TypeDef gpiod_regs;
RCC_TypeDef rcc_regs;
I2C_HandleTypeDef hbus_i2c4;
static int log_lines;
static char log_last[256];

static int fails, checks;
#define CHECK(c) \
    do { \
        checks++; \
        if (!(c) && fails++ < 30) \
            printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); \
    } while (0)

void log_write(int, const char *, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(log_last, sizeof log_last, fmt, ap);
    va_end(ap);
    log_lines++;
}

/* ---------------------------------------------------------------- temps, préemption */
static double t_us;                 /* temps qui passe */
static double access_us = 0.08;     /* durée d'un accès à un registre ; plus longue quand on ne fait qu'attendre */
static long accesses, preempt_at = -1;
static double preempt_us;
uint32_t HAL_GetTick(void) { return (uint32_t)(t_us / 1000.0); }

static int taken;
void xSemaphoreTake(SemaphoreHandle_t, uint32_t) { CHECK(!taken); taken = 1; }
void xSemaphoreGive(SemaphoreHandle_t) { CHECK(taken); taken = 0; }

/* ---------------------------------------------------------------- composant (tactile ou codec) */
#define BYTE_US 22.5                /* neuf bits à 400 kHz */
static uint8_t mem[256];
static bool present = true;
static struct { bool talking; uint8_t reg, shift; int bit; } slave;     /* `talking` : il émet, bit par bit */
static bool slave_sda(void) { return !slave.talking || slave.bit >= 8 || (slave.shift >> (7 - slave.bit) & 1); }

/* ---------------------------------------------------------------- périphérique */
typedef enum { IDLE, ADDR, TXWAIT, TXBYTE, TC, RXBYTE, RXHELD, STOPPING } phase_t;
static struct {
    phase_t ph;
    double due;
    uint32_t cr1, cr2, isr;
    bool rd, first_tx;
    int left;
    uint8_t tx, rx, held;
} p;
static double busy_lag, busy_off;   /* « occupé » retombe ce temps après la fin d'échange ; échéance, 0 : aucune */
static uint32_t moder, odr = 0x3000, enr;

static void go(phase_t ph, double us) { p.ph = ph; p.due = t_us + us; }
static void stop_soon(void) { go(STOPPING, 3); }

static void byte_from_slave(void)   /* le composant commence à émettre son octet suivant */
{
    slave.talking = true;
    slave.shift = mem[slave.reg++];
    slave.bit = 0;
    go(RXBYTE, BYTE_US);
}

static void byte_done(uint8_t b)    /* l'octet passe du registre à décalage à RXDR */
{
    p.rx = b;
    p.isr |= I2C_ISR_RXNE;
    p.left--;
    if (p.left > 0)
        byte_from_slave();
    else {
        slave.talking = false;      /* dernier octet non acquitté : il relâche SDA */
        if (p.cr2 & I2C_CR2_AUTOEND)
            stop_soon();
        else {
            p.isr |= I2C_ISR_TC;
            p.ph = TC;
        }
    }
}

static void step(void)              /* fait avancer le périphérique jusqu'à maintenant */
{
    if (!(enr & RCC_APB4ENR_I2C4EN))
        return;
    if (busy_off && t_us >= busy_off) {
        busy_off = 0;
        p.isr &= ~(uint32_t)I2C_ISR_BUSY;
    }
    while (p.ph != IDLE && p.ph != TXWAIT && p.ph != TC && p.ph != RXHELD && p.due <= t_us) {
        double now = t_us;
        t_us = p.due;               /* chaque étape part de la fin de la précédente */
        switch (p.ph) {
        case ADDR:
            if (!present) {
                p.isr |= I2C_ISR_NACKF;
                stop_soon();        /* fin d'échange automatique après un refus */
            } else if (p.rd) {
                byte_from_slave();
            } else {
                p.isr |= I2C_ISR_TXIS;
                p.first_tx = true;
                p.ph = TXWAIT;
            }
            break;
        case TXBYTE:
            if (p.first_tx)
                slave.reg = p.tx;
            else
                mem[slave.reg++] = p.tx;
            p.first_tx = false;
            if (--p.left > 0) {
                p.isr |= I2C_ISR_TXIS;
                p.ph = TXWAIT;
            } else if (p.cr2 & I2C_CR2_RELOAD) {
                p.isr |= I2C_ISR_TCR;
                p.ph = TC;
            } else if (p.cr2 & I2C_CR2_AUTOEND) {
                stop_soon();
            } else {
                p.isr |= I2C_ISR_TC;
                p.ph = TC;          /* SCL tenu à zéro : la suite dépend du programme */
            }
            break;
        case RXBYTE:
            slave.bit = 8;
            if (p.isr & I2C_ISR_RXNE) {
                p.held = slave.shift;
                p.ph = RXHELD;      /* octet précédent pas encore lu : SCL tenu à zéro */
            } else {
                byte_done(slave.shift);
            }
            break;
        case STOPPING:
            p.isr |= I2C_ISR_STOPF;
            if (busy_lag)
                busy_off = t_us + busy_lag;
            else
                p.isr &= ~(uint32_t)I2C_ISR_BUSY;
            slave.talking = false;
            p.ph = IDLE;
            break;
        default:
            break;
        }
        t_us = now;
    }
}

/* Où en est le composant quand on l'abandonne au milieu d'un octet : au bit atteint */
static void slave_freeze(void)
{
    if (p.ph == RXBYTE)
        slave.bit = (int)((BYTE_US - (p.due - t_us)) / (BYTE_US / 9));
}

static bool scl, sda;               /* lignes, vues quand les broches sont commandées à la main */
static void lines(void)
{
    if ((moder >> 24 & 3) != 1)
        return;
    bool c = odr >> 12 & 1, d = (odr >> 13 & 1);
    if (scl && !c && slave.talking && ++slave.bit > 8)
        slave.talking = false;      /* neuvième coup, SDA haut : non acquitté, il se tait */
    if (scl && c && !sda && d)
        slave.talking = false;      /* fin d'échange */
    if (scl && c && sda && !d)
        slave.talking = false;      /* début : il écoute */
    scl = c;
    sda = d;
}

reg::operator uint32_t() const
{
    t_us += access_us;
    if (accesses++ == preempt_at)
        t_us += preempt_us;         /* une autre tâche tourne ; le bus continue */
    step();
    switch (id) {
    case R_CR1: return p.cr1;
    case R_CR2: return p.cr2;
    case R_ISR: return enr & RCC_APB4ENR_I2C4EN ? p.isr : 0;
    case R_RXDR: {
        uint8_t v = p.rx;
        p.isr &= ~(uint32_t)I2C_ISR_RXNE;
        if (p.ph == RXHELD)
            byte_done(p.held);
        return v;
    }
    case R_MODER: return moder;
    case R_IDR: return (odr & 0x1000) | ((odr & 0x2000) && slave_sda() ? 0x2000 : 0);
    case R_ENR: return enr;
    }
    return 0;
}

uint32_t reg::operator=(uint32_t v)
{
    t_us += access_us;
    if (accesses++ == preempt_at)
        t_us += preempt_us;
    step();
    switch (id) {
    case R_CR1:
        if ((p.cr1 & I2C_CR1_PE) && !(v & I2C_CR1_PE)) {
            slave_freeze();
            p.isr = I2C_ISR_TXE;
            busy_off = 0;
            p.cr2 &= ~(uint32_t)(I2C_CR2_START | I2C_CR2_STOP | I2C_CR2_NACK);
            p.ph = IDLE;
        }
        p.cr1 = v;
        break;
    case R_CR2:
        p.cr2 = v & ~(uint32_t)(I2C_CR2_START | I2C_CR2_STOP);
        if (!(p.cr1 & I2C_CR1_PE))
            break;
        if ((v & I2C_CR2_START) && (p.ph == IDLE || p.ph == TC)) {
            if (p.ph == IDLE && !slave_sda()) {
                p.isr |= I2C_ISR_ARLO;      /* SDA tenu à zéro : pas de début d'échange possible */
                break;
            }
            p.isr = (p.isr & ~(uint32_t)(I2C_ISR_TC | I2C_ISR_STOPF)) | I2C_ISR_BUSY;
            p.rd = v & I2C_CR2_RD_WRN;
            p.left = (int)(v >> 16 & 0xFF);
            go(ADDR, BYTE_US);
        } else if (p.ph == TC && (p.isr & I2C_ISR_TCR) && (v >> 16 & 0xFF)) {
            p.isr = (p.isr & ~(uint32_t)I2C_ISR_TCR) | I2C_ISR_TXIS;    /* la suite du même échange */
            p.left = (int)(v >> 16 & 0xFF);
            p.ph = TXWAIT;
        } else if ((v & I2C_CR2_STOP) && p.ph == TC) {
            p.isr &= ~(uint32_t)I2C_ISR_TC;
            stop_soon();
        }
        break;
    case R_ICR:
        p.isr &= ~(v & (I2C_ISR_STOPF | I2C_ISR_NACKF | I2C_ISR_ARLO | I2C_ISR_BERR | I2C_ISR_OVR));
        break;
    case R_ISR:
        break;                      /* TXE : vide TXDR */
    case R_TXDR:
        p.tx = (uint8_t)v;
        if (p.ph == TXWAIT) {
            p.isr &= ~(uint32_t)I2C_ISR_TXIS;
            go(TXBYTE, BYTE_US);
        }
        break;
    case R_MODER:
        moder = v;
        lines();
        break;
    case R_BSRR:
        odr = (odr | (v & 0xFFFF)) & ~(v >> 16);
        lines();
        break;
    case R_ENR:
        enr = v;
        break;
    }
    return v;
}

/* ---------------------------------------------------------------- le tactile, par le vrai pilote du composant */
#define TOUCH 0x70
#define TIMEOUT_MS 20
static int32_t ts_read(void *, uint8_t r, uint8_t *d, uint16_t n)
{
    return HAL_I2C_Mem_Read(&hbus_i2c4, TOUCH, r, I2C_MEMADD_SIZE_8BIT, d, n, TIMEOUT_MS) == HAL_OK ? 0 : -8;
}
static FT6X06_Object_t ts;
int32_t BSP_TS_GetState(uint32_t, TS_State_t *st)
{
    FT6X06_State_t f;
    ts.Ctx.ReadReg = ts_read;
    ts.Ctx.handle = &ts;
    if (FT6X06_GetState(&ts, &f) < 0)
        return -5;
    st->TouchDetected = f.TouchDetected;
    if (f.TouchDetected) {      /* (les axes de l'écran sont échangés : sans importance ici) */
        st->TouchX = f.TouchX;
        st->TouchY = f.TouchY;
    }
    return BSP_ERROR_NONE;
}
uint32_t xTaskGetTickCount(void) { return HAL_GetTick(); }

/* Le doigt posé en 257, 300, ou personne */
static void finger(bool on)
{
    static const uint8_t yes[5] = {1, 0x81, 0x01, 0x01, 0x2C}, no[5] = {0, 0xFF, 0xFF, 0xFF, 0xFF};
    memcpy(mem + 2, on ? yes : no, 5);
}

/* Une lecture par le pilote de ST seul, comme la radio 0.18.0 : le doigt est-il vu, ou son absence ? */
static bool sees_raw(bool on)
{
    TS_State_t st = {0, 0, 0};
    if (BSP_TS_GetState(0, &st) != BSP_ERROR_NONE)
        return false;
    return on ? st.TouchDetected == 1 && st.TouchX == 257 && st.TouchY == 300 : st.TouchDetected == 0;
}

static bool sees(bool on)
{
    static int32_t x, y;        /* gardés d'une lecture à l'autre, comme dans display.c */
    bool down = false;
    if (!touch_get(&down, &x, &y))
        return false;
    return on ? down && x == 257 && y == 300 : !down;
}

static void power_on(void)
{
    memset(&p, 0, sizeof p);
    memset(&slave, 0, sizeof slave);
    p.cr1 = I2C_CR1_PE;
    p.isr = I2C_ISR_TXE;
    enr = RCC_APB4ENR_I2C4EN | RCC_APB4ENR_RTCAPBEN;
    moder = 0xA000000;
    odr = 0x3000;
    scl = sda = true;
    present = true;
    preempt_at = -1;
    busy_lag = busy_off = 0;
    memset(&hbus_i2c4, 0, sizeof hbus_i2c4);
    hbus_i2c4.Instance = I2C4;
    hbus_i2c4.State = HAL_I2C_STATE_READY;
}

/* Cinq cents millisecondes de vie ordinaire : un doigt se pose et se lève. Combien de lectures justes sur 50 ? */
static int life(bool (*see)(bool))
{
    int n = 0;
    access_us = 50;             /* attendre un bus bloqué prend beaucoup d'accès */
    for (int i = 0; i < 50; i++, t_us += 10000) {
        finger(i / 10 & 1);
        n += see(i / 10 & 1);
    }
    access_us = 0.08;
    return n;
}

int main(void)
{
    for (int i = 0; i < 256; i++)
        mem[i] = (uint8_t)(i * 37 + 11);

    /* --- Sans rien autour : tout est juste, rien au journal */
    power_on();
    CHECK(life(sees_raw) == 50 && life(sees) == 50 && log_lines == 0);
    finger(true);
    accesses = 0;
    double t0 = t_us;
    CHECK(sees_raw(true));
    const long per_read = accesses;
    const double read_us = t_us - t0;
    printf("une lecture du tactile : %ld accès aux registres, %.0f µs\n", per_read, read_us);

    /* --- Une autre tâche prend la main à chaque instant possible de la lecture, une fois */
    for (double hold : {5000.0, 19000.0, 41000.0}) {
        int dead = 0, wrong = 0, tries = 0, cured = 0, freed = 0, lines = 0;
        for (int on = 0; on < 2; on++)
            for (long k = 0; k < per_read; k++) {
                tries++;
                /* le poste en 0.18.0 : la lecture rate-t-elle, et la suite ? */
                power_on();
                finger(on);
                preempt_us = hold;
                accesses = 0;
                preempt_at = k;
                bool ok = sees_raw(on);
                int later = life(sees_raw);
                wrong += !ok;
                dead += later < 50;
                /* avec touch.c et i2c_bus.c : cette lecture-là est déjà juste, et toute la suite aussi */
                power_on();
                finger(on);
                accesses = 0;
                preempt_at = k;
                int n0 = log_lines;
                uint32_t f0 = n_freed;
                cured += sees(on);
                CHECK(life(sees) == 50);
                freed += n_freed != f0;
                lines += log_lines - n0;
            }
        printf("une tâche prend la main %2.0f ms : avec le pilote de ST seul, %4d lectures fausses et tactile perdu pour de bon "
               "%4d fois sur %d ; avec touch.c, 0 et 0 (bus remis en ordre %d fois)\n", hold / 1000, wrong, dead, tries, freed);
        CHECK(cured == tries && lines <= 20);
        if (hold < 20000)
            CHECK(dead == 0 && freed == 0);         /* sous le délai du pilote : rien à réparer */
        else
            CHECK(dead > tries / 2 && freed >= dead);
    }
    printf("au journal : %s\n", log_last);

    /* --- Laissé en désordre par l'un, trouvé par l'autre : le codec prend le verrou, le bus est à lui */
    int left = 0;
    for (long k = 0; k < per_read; k++) {
        power_on();
        finger(true);
        accesses = 0;
        preempt_at = k;
        preempt_us = 41000;
        if (sees_raw(true))
            continue;
        left++;
        t_us += 1000;
        uint8_t w[2] = {0xA5, 0x5A}, r[2] = {0, 0};
        i2c_bus_lock();
        CHECK(!(p.isr & (I2C_ISR_BUSY | I2C_ISR_RXNE)));
        CHECK(HAL_I2C_Mem_Write(&hbus_i2c4, 0x34, 0x40, I2C_MEMADD_SIZE_8BIT, w, 2, TIMEOUT_MS) == HAL_OK);
        CHECK(HAL_I2C_Mem_Read(&hbus_i2c4, 0x34, 0x40, I2C_MEMADD_SIZE_8BIT, r, 2, TIMEOUT_MS) == HAL_OK);
        i2c_bus_unlock();
        CHECK(mem[0x40] == 0xA5 && mem[0x41] == 0x5A && r[0] == 0xA5 && r[1] == 0x5A);
    }
    CHECK(left > 0);

    /* --- Une impulsion sur les fils : le périphérique croit à un début d'échange, et attend une fin qui ne vient pas */
    power_on();
    p.isr |= I2C_ISR_BUSY;
    CHECK(life(sees_raw) == 0);
    p.isr |= I2C_ISR_BUSY;
    CHECK(life(sees) == 50);

    /* --- « Occupé » qui retombe un peu après la fin d'échange : le bus est en ordre, rien n'est à refaire */
    for (double lag : {0.3, 2.0, 10.0, 40.0}) {
        power_on();
        busy_lag = lag;
        uint32_t f = n_freed;
        double longest = 0;
        for (int i = 0; i < 200; i++, t_us += 10000) {
            finger(i / 10 & 1);
            double at = t_us;
            CHECK(sees(i / 10 & 1));
            longest = t_us - at > longest ? t_us - at : longest;
        }
        CHECK(n_freed == f && longest < read_us + 120);         /* une lecture, pas deux */
        printf("« occupé » en retard de %4.1f µs : %u remise(s) en marche, lecture la plus longue %.0f µs\n", lag, (unsigned)(n_freed - f), longest);
    }

    /* --- Composant muet (débranché, en panne) : rien à remettre en ordre, dit une fois, et son retour aussi */
    power_on();
    present = false;
    int n0 = log_lines;
    uint32_t f0 = n_freed;
    CHECK(life(sees) == 0 && log_lines == n0);
    CHECK(life(sees) == 0 && life(sees) == 0 && life(sees) == 0 && log_lines == n0 + 1 && n_freed == f0);
    printf("au journal : tactile %s\n", log_last);
    present = true;
    CHECK(life(sees) == 50 && log_lines == n0 + 2);
    printf("au journal : tactile %s\n", log_last);

    /* --- Doigt posé et immobile : au bout d'une minute, dit une fois ; levé, dit aussi */
    n0 = log_lines;
    finger(true);
    for (int i = 0; i < 7000; i++, t_us += 10000)
        CHECK(sees(true));
    CHECK(log_lines == n0 + 1);
    printf("au journal : tactile, %s\n", log_last);
    finger(false);
    CHECK(sees(false) && log_lines == n0 + 2);

    /* --- Horloges de l'I2C4 coupées (panne du 18/12/2026) : relancées, tactile de retour */
    power_on();
    enr = RCC_APB4ENR_LPUART1EN;
    finger(true);
    sees(true);
    CHECK((enr & (RCC_APB4ENR_I2C4EN | RCC_APB4ENR_RTCAPBEN)) == (RCC_APB4ENR_I2C4EN | RCC_APB4ENR_RTCAPBEN));
    CHECK(life(sees) == 50);

    /* --- Pas encore initialisé : on n'y touche pas */
    power_on();
    hbus_i2c4.State = HAL_I2C_STATE_RESET;
    CHECK(!i2c_bus_repair() && hbus_i2c4.State == HAL_I2C_STATE_RESET);

    /* --- Broches rendues au périphérique, lignes relâchées */
    CHECK((moder >> 24 & 0xF) == 0xA && (odr & 0x3000) == 0x3000);

    printf("bus I2C du tactile et du codec : %d contrôles, %d échec(s)\n", checks, fails);
    return fails != 0;
}
