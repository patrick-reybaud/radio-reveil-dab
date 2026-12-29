#include "btlink.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <math.h>

#include "FreeRTOS.h"
#include "btaudio.h"
#include "btctl.h"
#include "bugctl.h"
#include "duoctl.h"
#include "btspk.h"
#include "btlink_proto.h"
#include "fwupdate.h"
#include "jrnlink.h"
#include "log.h"
#include "main.h"
#include "majauto.h"
#include "queue.h"
#include "rpplayer.h"
#include "sons.h"
#include "stm32h7xx_hal.h"
#include "task.h"
#include "telctl.h"
#include "wifictl.h"

#define POLL_MS 100       /* période des échanges au repos */
#define DATA_POLL_MS 10   /* des données sont attendues du modem (replay) */
#define DEFAULT_DIV 32    /* 100 MHz / 32 = 3,125 MHz */
#define CS_SETUP_US 40    /* CS bas avant le premier front d'horloge */
#define LOST_AFTER 5      /* échecs consécutifs avant de déclarer la liaison perdue */
#define BT_OFF_MS 1500    /* mise en veille : délai laissé au modem pour couper son Bluetooth (BTstack
                           * se donne 1 s pour déconnecter le téléphone et l'enceinte) */
#define BT_OFF_POLL_MS 10 /* échanges rapprochés pendant ce temps : un événement par paquet */
#define MODEM_STUCK_MS 30000  /* liaison absente aussi longtemps, radio éveillée : le modem est relancé */
#define MODEM_STUCK_TRIES 3   /* fois de suite, puis on attend le prochain réveil */

static SPI_HandleTypeDef hspi;
static DMA_HandleTypeDef hdma_rx, hdma_tx;
static uint8_t tx_buf[BL_PACKET_SIZE] __attribute__((section(".dma_buffers"), aligned(32)));
static uint8_t rx_buf[BL_PACKET_SIZE] __attribute__((section(".dma_buffers"), aligned(32)));

static TaskHandle_t task;
static QueueHandle_t out_q;   /* commandes à envoyer : chaînes de BL_MSG_MAX octets */

/* Levés par les interruptions, lus par la tâche */
static volatile bool ready_edge, xfer_done, xfer_err;

/* Demandes de la console, exécutées par la tâche */
static volatile uint32_t req_test_ms;
static volatile uint16_t req_test_div, req_div;
static volatile bool req_test_blind;
static volatile bool req_reset, req_probe;
static volatile uint32_t req_tone_ms;
/* Veille du modem : demandée par la tâche principale, exécutée par celle-ci */
static volatile bool want_sleep, asleep;
static bool bt_off_seen;      /* le modem a répondu « BT OFF » */
/* « bt rate » : débit réel de la recopie (48 kHz) et de l'envoi à l'enceinte (44,1 kHz) sur
 * 60 s, mesuré avec le tick FreeRTOS (quartz HSE) : 1 ms sur 60 s, soit 17 ppm de résolution */
static volatile bool req_rate;
static struct {
    bool on;
    TickType_t t0;
    uint32_t in0, out0;
} rate;

static void rate_poll(void)
{
    btspk_stats_t k;
    if (req_rate) {
        req_rate = false;
        btspk_stats(&k);
        rate.t0 = xTaskGetTickCount();
        rate.in0 = k.in_frames;
        rate.out0 = k.out_frames;
        rate.on = true;
        LOG("bt", "mesure des débits vers l'enceinte : 60 s");
        return;
    }
    if (!rate.on || xTaskGetTickCount() - rate.t0 < pdMS_TO_TICKS(60000))
        return;
    rate.on = false;
    btspk_stats(&k);
    double s = (double)(xTaskGetTickCount() - rate.t0) * portTICK_PERIOD_MS / 1000.0;
    double fin = (k.in_frames - rate.in0) / s, fout = (k.out_frames - rate.out0) / s;
    LOG("bt", "recopie %.1f trames/s (%+.0f ppm / 48 kHz), envoi %.1f trames/s (%+.0f ppm / 44,1 kHz), correction %ld ppm",
        fin, (fin / 48000.0 - 1) * 1e6, fout, (fout / 44100.0 - 1) * 1e6, (long)k.ppm);
}
static volatile uint16_t cs_setup_us = CS_SETUP_US;
static volatile uint8_t dump_left = 3;   /* paquets refusés encore à afficher */

/* Les deux entrées de la liaison peuvent échanger leurs rôles, selon que le fil de MISO (IO22
 * de l'ESP32) arrive sur D12 ou sur D3. D12 (PJ11) et D3 (PF8) savent toutes deux être
 * SPI5_MISO, et toutes deux entrer sur un timer pour capter le front de PRÊT. Tant que la
 * liaison n'est pas établie, la tâche essaie les deux rôles tour à tour. */
enum { MISO_ON_D12 = 0, MISO_ON_D3 = 1 };
static uint8_t roles = MISO_ON_D3;

static struct {
    bool up;
    uint16_t div;
    uint8_t tx_seq, rx_seq;
    bool have_prev;           /* un échange précédent permet de contrôler l'acquittement */
    uint8_t peer_ack;         /* acquittement lu dans le paquet précédent du modem */
    bool audio_hot;           /* un flux arrive : échanges sans pause, même si un paquet est vide */
    TickType_t audio_until;   /* fin du mode « flux », prolongée à chaque paquet qui porte du son */
    bool phone_hot;           /* du son du téléphone est passé dans la demi-seconde : audio_until est à jour */
    bool last_empty;          /* le dernier paquet du flux ne portait pas de son */
    bool data_asked;          /* notre dernier paquet demandait des données (replay) */
    bool data_hot;            /* elles arrivent : échanges sans pause */
    bool peer_spk;            /* le modem envoie le son à une enceinte */
    uint16_t spk_fill, spk_space; /* son en attente chez lui pour l'enceinte, place libre */
    uint8_t spk_sent;         /* trames mises dans notre paquet précédent */
    uint8_t spk_inflight;     /* et dans celui d'avant, tant que le relevé du modem ne le compte pas (échange en cours) */
    TickType_t spk_at;        /* heure de ce relevé : il joue 44,1 trames par milliseconde depuis */
    TickType_t xfer_at;       /* fin de l'échange précédent */
    bool spk_short;           /* la radio n'avait pas tout le son demandé pour ce paquet */
    uint8_t spk_wait;         /* millisecondes à laisser passer avant le prochain échange (enceinte seule) */
    bool peer_bad_valid;
    uint16_t peer_bad_last;
    uint32_t fails;
    /* compteurs depuis le démarrage */
    uint32_t packets;         /* échanges menés à terme */
    uint32_t miso_bad;        /* paquets de l'ESP32 reçus en erreur */
    uint32_t mosi_miss;       /* nos paquets non acquittés par l'ESP32 */
    uint32_t peer_bad;        /* paquets en erreur comptés par l'ESP32 */
    uint32_t ready_timeouts;  /* « prêt » non vu dans le délai */
    uint32_t xfer_errors;     /* transferts SPI/DMA échoués */
    char hello[BL_MSG_MAX + 1];
} st;

static struct {
    bool on;
    bool blind;   /* sans attendre PRÊT : un échange toutes les 5 ms, résultat sur la console de l'ESP32 */
    TickType_t t0, end;
    uint16_t saved_div;
    uint32_t packets, miso_bad, mosi_miss, peer_bad, ready_timeouts, xfer_errors;
} test;

/* ---------------------------------------------------------------- matériel */

static inline void cs(bool low)
{
    HAL_GPIO_WritePin(GPIOK, GPIO_PIN_1, low ? GPIO_PIN_RESET : GPIO_PIN_SET);
}

static inline bool ready_level(void)
{
    /* actif bas ; PRÊT est sur la broche qui ne porte pas MISO */
    return (roles == MISO_ON_D12 ? HAL_GPIO_ReadPin(GPIOF, GPIO_PIN_8) : HAL_GPIO_ReadPin(GPIOJ, GPIO_PIN_11)) ==
           GPIO_PIN_RESET;
}

static void delay_us(uint32_t us)
{
    /* system_core_khz() et non SystemCoreClock, que la HAL réécrit à chaque lecture d'une fréquence */
    uint32_t t0 = DWT->CYCCNT, n = us * (system_core_khz() / 1000u);
    while (DWT->CYCCNT - t0 < n) {
    }
}

static uint32_t div_to_mbr(uint16_t div)
{
    switch (div) {
    case 4: return SPI_BAUDRATEPRESCALER_4;
    case 8: return SPI_BAUDRATEPRESCALER_8;
    case 16: return SPI_BAUDRATEPRESCALER_16;
    case 32: return SPI_BAUDRATEPRESCALER_32;
    case 64: return SPI_BAUDRATEPRESCALER_64;
    case 128: return SPI_BAUDRATEPRESCALER_128;
    case 256: return SPI_BAUDRATEPRESCALER_256;
    default: return 0xFFFFFFFFu;
    }
}

/* Change le diviseur d'horloge ; le SPI est à l'arrêt entre deux échanges */
static bool set_div(uint16_t div)
{
    uint32_t mbr = div_to_mbr(div);
    if (mbr == 0xFFFFFFFFu)
        return false;
    hspi.Init.BaudRatePrescaler = mbr;
    MODIFY_REG(SPI5->CFG1, SPI_CFG1_MBR, mbr);
    st.div = div;
    return true;
}

static uint32_t bus_hz(void)
{
    return HAL_RCC_GetPCLK2Freq() / st.div;
}

/* Broches du bus. drive = false : SCK et MOSI relâchées (haute impédance), pour que l'ESP32
 * puisse mesurer ses propres broches ; CS reste une sortie.
 *
 * Fronts les plus doux que la puce sache faire (de l'ordre de 17 ns au lieu de 5, d'après sa fiche
 * technique) : à 3 MHz ils suffisent, et ce sont les fronts qui rayonnent jusque dans la bande du DAB+. Sur le poste, la réception du bloc 8B
 * (197,6 MHz) passait de zéro trame fausse à une sur deux dès que le bus travaillait sans pause :
 * son vers une enceinte, fichier d'une mise à jour, journal lu par la page (journal du 26/12/2026). */
static void bus_pins(bool drive)
{
    GPIO_InitTypeDef g = {0};
    /* CS (D10, PK1) : sortie, repos haut */
    cs(false);
    g.Pin = GPIO_PIN_1;
    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOK, &g);
    /* SCK (D13, PK0) */
    g.Pin = GPIO_PIN_0;
    g.Mode = drive ? GPIO_MODE_AF_PP : GPIO_MODE_ANALOG;
    g.Alternate = GPIO_AF5_SPI5;
    HAL_GPIO_Init(GPIOK, &g);
    /* MOSI (D11, PJ10) */
    g.Pin = GPIO_PIN_10;
    HAL_GPIO_Init(GPIOJ, &g);
}

/* Réarme la capture du front de PRÊT. L'interruption se coupe après un front : si la ligne
 * portait autre chose que PRÊT (mauvais rôle), elle ne peut pas monopoliser le processeur. */
static void ready_rearm(void)
{
    ready_edge = false;
    if (roles == MISO_ON_D12) {
        TIM13->SR = ~TIM_SR_CC1IF;
        TIM13->DIER |= TIM_DIER_CC1IE;
    } else {
        TIM1->SR = ~TIM_SR_CC2IF;
        TIM1->DIER |= TIM_DIER_CC2IE;
    }
}

/* Attribue MISO et PRÊT à D12 (PJ11) et D3 (PF8).
 * MISO : fonction SPI5_MISO, sans tirage (côté ESP32 ce peut être IO12, lue au démarrage).
 * PRÊT : entrée de capture d'un timer, front descendant, tirage haut : sans ESP32, ou ESP32 en
 * reset, la ligne se lit « pas prêt ». Un timer plutôt qu'une ligne EXTI : celles de ces
 * broches servent au réveil et power.c les masque hors veille. */
static void set_roles(uint8_t r)
{
    GPIO_InitTypeDef g = {0};
    TIM13->DIER = 0;
    TIM1->DIER = 0;
    roles = r;
    g.Speed = GPIO_SPEED_FREQ_MEDIUM;
    g.Mode = GPIO_MODE_AF_PP;
    /* D12, PJ11 : SPI5_MISO (AF5) ou TIM1_CH2 (AF1) */
    g.Pin = GPIO_PIN_11;
    g.Pull = r == MISO_ON_D12 ? GPIO_NOPULL : GPIO_PULLUP;
    g.Alternate = r == MISO_ON_D12 ? GPIO_AF5_SPI5 : GPIO_AF1_TIM1;
    HAL_GPIO_Init(GPIOJ, &g);
    /* D3, PF8 : TIM13_CH1 (AF9) ou SPI5_MISO (AF5) */
    g.Pin = GPIO_PIN_8;
    g.Pull = r == MISO_ON_D12 ? GPIO_PULLUP : GPIO_NOPULL;
    g.Alternate = r == MISO_ON_D12 ? GPIO_AF9_TIM13 : GPIO_AF5_SPI5;
    HAL_GPIO_Init(GPIOF, &g);
    ready_rearm();
}

static void hw_init(void)
{
    __HAL_RCC_GPIOF_CLK_ENABLE();
    __HAL_RCC_GPIOJ_CLK_ENABLE();
    __HAL_RCC_GPIOK_CLK_ENABLE();
    __HAL_RCC_SPI5_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();
    __HAL_RCC_TIM13_CLK_ENABLE();
    __HAL_RCC_TIM1_CLK_ENABLE();

    /* Compteur de cycles pour les délais en microsecondes */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->LAR = 0xC5ACCE55;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    GPIO_InitTypeDef g = {0};
    bus_pins(true);
    /* RST de l'ESP32 (D7, PJ0) : drain ouvert, relâché */
    HAL_GPIO_WritePin(GPIOJ, GPIO_PIN_0, GPIO_PIN_SET);
    g.Pin = GPIO_PIN_0;
    g.Mode = GPIO_MODE_OUTPUT_OD;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    g.Alternate = 0;
    HAL_GPIO_Init(GPIOJ, &g);
    /* Timers de capture du front descendant de PRÊT : TIM13 voie 1 (D3) et TIM1 voie 2 (D12),
     * filtre de 8 périodes. Un seul des deux a son interruption active, voir set_roles(). */
    TIM13->CR1 = 0;
    TIM13->PSC = 0;
    TIM13->ARR = 0xFFFF;
    TIM13->CCMR1 = TIM_CCMR1_CC1S_0 | (3u << TIM_CCMR1_IC1F_Pos);
    TIM13->CCER = TIM_CCER_CC1E | TIM_CCER_CC1P;
    TIM13->CR1 = TIM_CR1_CEN;
    TIM1->CR1 = 0;
    TIM1->PSC = 0;
    TIM1->ARR = 0xFFFF;
    TIM1->CCMR1 = TIM_CCMR1_CC2S_0 | (3u << TIM_CCMR1_IC2F_Pos);
    TIM1->CCER = TIM_CCER_CC2E | TIM_CCER_CC2P;
    TIM1->CR1 = TIM_CR1_CEN;
    set_roles(roles);

    hdma_rx.Instance = DMA1_Stream0;
    hdma_rx.Init.Request = DMA_REQUEST_SPI5_RX;
    hdma_rx.Init.Direction = DMA_PERIPH_TO_MEMORY;
    hdma_rx.Init.PeriphInc = DMA_PINC_DISABLE;
    hdma_rx.Init.MemInc = DMA_MINC_ENABLE;
    hdma_rx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    hdma_rx.Init.MemDataAlignment = DMA_MDATAALIGN_BYTE;
    hdma_rx.Init.Mode = DMA_NORMAL;
    hdma_rx.Init.Priority = DMA_PRIORITY_HIGH;
    hdma_rx.Init.FIFOMode = DMA_FIFOMODE_DISABLE;
    HAL_DMA_Init(&hdma_rx);
    __HAL_LINKDMA(&hspi, hdmarx, hdma_rx);

    hdma_tx = hdma_rx;
    hdma_tx.Instance = DMA1_Stream1;
    hdma_tx.Init.Request = DMA_REQUEST_SPI5_TX;
    hdma_tx.Init.Direction = DMA_MEMORY_TO_PERIPH;
    HAL_DMA_Init(&hdma_tx);
    __HAL_LINKDMA(&hspi, hdmatx, hdma_tx);

    hspi.Instance = SPI5;
    hspi.Init.Mode = SPI_MODE_MASTER;
    hspi.Init.Direction = SPI_DIRECTION_2LINES;
    hspi.Init.DataSize = SPI_DATASIZE_8BIT;
    hspi.Init.CLKPolarity = SPI_POLARITY_LOW;
    hspi.Init.CLKPhase = SPI_PHASE_2EDGE;   /* mode 1 : imposé par l'esclave ESP32 en DMA */
    hspi.Init.NSS = SPI_NSS_SOFT;
    hspi.Init.BaudRatePrescaler = div_to_mbr(DEFAULT_DIV);
    hspi.Init.FirstBit = SPI_FIRSTBIT_MSB;
    hspi.Init.TIMode = SPI_TIMODE_DISABLE;
    hspi.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
    hspi.Init.NSSPMode = SPI_NSS_PULSE_DISABLE;
    hspi.Init.NSSPolarity = SPI_NSS_POLARITY_LOW;
    hspi.Init.FifoThreshold = SPI_FIFO_THRESHOLD_01DATA;
    hspi.Init.MasterSSIdleness = SPI_MASTER_SS_IDLENESS_00CYCLE;
    hspi.Init.MasterInterDataIdleness = SPI_MASTER_INTERDATA_IDLENESS_00CYCLE;
    hspi.Init.MasterReceiverAutoSusp = SPI_MASTER_RX_AUTOSUSP_DISABLE;
    hspi.Init.MasterKeepIOState = SPI_MASTER_KEEP_IO_STATE_ENABLE;   /* SCK tenue entre deux échanges */
    hspi.Init.IOSwap = SPI_IO_SWAP_DISABLE;
    HAL_SPI_Init(&hspi);
    st.div = DEFAULT_DIV;

    /* Priorités compatibles avec les appels FreeRTOS depuis les interruptions (≥ 5) */
    static const IRQn_Type irqs[] = {DMA1_Stream0_IRQn, DMA1_Stream1_IRQn, SPI5_IRQn, TIM8_UP_TIM13_IRQn,
                                     TIM1_CC_IRQn};
    for (unsigned i = 0; i < sizeof irqs / sizeof irqs[0]; i++) {
        HAL_NVIC_SetPriority(irqs[i], 6, 0);
        HAL_NVIC_EnableIRQ(irqs[i]);
    }
}

/* ---------------------------------------------------------------- interruptions */

static void wake_from_isr(void)
{
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(task, &woken);
    portYIELD_FROM_ISR(woken);
}

void DMA1_Stream0_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&hdma_rx);
}

void DMA1_Stream1_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&hdma_tx);
}

void SPI5_IRQHandler(void)
{
    HAL_SPI_IRQHandler(&hspi);
}

void TIM8_UP_TIM13_IRQHandler(void)
{
    if (TIM13->SR & TIM_SR_CC1IF) {
        TIM13->SR = ~TIM_SR_CC1IF;
        TIM13->DIER &= ~TIM_DIER_CC1IE;   /* un seul front par échange, voir ready_rearm() */
        ready_edge = true;
        wake_from_isr();
    }
}

void TIM1_CC_IRQHandler(void)
{
    if (TIM1->SR & TIM_SR_CC2IF) {
        TIM1->SR = ~TIM_SR_CC2IF;
        TIM1->DIER &= ~TIM_DIER_CC2IE;
        ready_edge = true;
        wake_from_isr();
    }
}

/* Fin du dernier bit : CS remonte ici, sans attendre la tâche. L'ESP32 clôt son échange dès que
 * les 1 024 octets sont passés, puis se réarme ; un CS encore bas à ce moment lui fait voir un
 * échange vide. La capture de PRÊT est réarmée juste avant : le front qui suit est un nouveau
 * front. */
void HAL_SPI_TxRxCpltCallback(SPI_HandleTypeDef *h)
{
    if (h == &hspi) {
        ready_rearm();
        cs(false);
        xfer_done = true;
        wake_from_isr();
    }
}

void HAL_SPI_ErrorCallback(SPI_HandleTypeDef *h)
{
    if (h == &hspi) {
        ready_rearm();
        cs(false);
        xfer_err = true;
        wake_from_isr();
    }
}

/* ---------------------------------------------------------------- échanges */

/* Attend que `*flag` soit levé par une interruption, au plus `ms` millisecondes */
static bool wait_flag(const volatile bool *flag, const volatile bool *flag2, uint32_t ms)
{
    TickType_t t0 = xTaskGetTickCount(), span = pdMS_TO_TICKS(ms);
    while (!*flag && !(flag2 && *flag2)) {
        TickType_t el = xTaskGetTickCount() - t0;
        if (el >= span)
            break;
        ulTaskNotifyTake(pdTRUE, span - el);
    }
    return *flag;
}

static struct {
    bool pending;
    TickType_t at;
    uint16_t radio_ms, module_ms;
    int16_t ppm;
} adv;
#define ADV_LATER_MS 500u

static void adv_poll(void)
{
    if (!adv.pending || xTaskGetTickCount() - adv.at < pdMS_TO_TICKS(ADV_LATER_MS))
        return;
    adv.pending = false;
    LOG("bt", "avance du son vers l'enceinte à la mesure : radio %u ms (%d ppm), module %u ms", (unsigned)adv.radio_ms,
        (int)adv.ppm, (unsigned)adv.module_ms);
}

static void on_event(const char *msg)
{
    /* Les demandes de la page au sujet du journal ne s'y écrivent pas : elle le lit par morceaux,
     * et chaque lecture y ajouterait une ligne */
    if (jrnlink_message(msg))
        return;
    /* Ni celles de sa télécommande : un mot toutes les deux secondes tant que la page est ouverte.
     * Les ordres exécutés, eux, s'y écrivent (telctl.c). */
    if (telctl_event(msg))
        return;
    /* « ERR … » : le modem refuse une demande, ou signale un défaut chez lui */
    log_write(!strncmp(msg, "ERR", 3) ? LOG_WARN : LOG_INFO, "bt", "← %s", msg);
    if (!strcmp(msg, "BT OFF"))
        bt_off_seen = true;
    if (sons_message(msg))       /* avant la mise à jour, qui prend tous les messages « FILE … » */
        return;
    if (fwupdate_message(msg))
        return;
    majauto_event(msg);          /* mise à jour par GitHub : il note, les autres reçoivent aussi */
    wifictl_event(msg);          /* Wi-Fi : il regarde, les autres reçoivent aussi */
    bugctl_event(msg);           /* déclaration d'un bug : de même */
    if (replay_link_event(msg))
        return;
    /* Mesure du retard de l'enceinte : ce que la radio et le module gardaient d'avance à ce moment-là. Le reste
     * du retard mesuré est à l'enceinte ; d'une mesure à l'autre, on voit ainsi qui a bougé. Relevé avant que la
     * mesure soit traitée, écrit plus tard (adv_poll) : chaque ligne du journal retient cette tâche une dizaine
     * de millisecondes (port série), celles d'une fin de mesure en font déjà 35, et à 46 la conversion croit que
     * le module a vidé son avance et repart pour rien (relecture du 29/12/2026). */
    if (!strncmp(msg, "MIC OK ", 7)) {
        btspk_stats_t k;
        btspk_stats(&k);
        adv.radio_ms = (uint16_t)(k.level / 48u);
        adv.ppm = (int16_t)k.ppm;
        adv.module_ms = (uint16_t)((uint32_t)st.spk_fill * 10u / 441u);
        adv.at = xTaskGetTickCount();
        adv.pending = true;
    }
    btctl_event(msg);
    if (!strncmp(msg, "HELLO", 5))
        snprintf(st.hello, sizeof st.hello, "%s", msg + (msg[5] == ' ' ? 6 : 5));
}

/* Le module a-t-il manqué de son pour l'enceinte ? Il en garde 93 ms d'avance ; quand la liaison ne lui en porte
 * plus pendant plus longtemps que cela (lui ou la radio arrêtés un instant : son Wi-Fi qui démarre, un secteur de
 * la mémoire flash de la radio qui s'efface), son anneau se vide et il envoie du silence à l'enceinte. Rien ne
 * le disait à la radio, et l'enceinte restait décalée du poste jusqu'à la mesure suivante, faite à la main (poste
 * du 29/12/2026 : 0,8 s de silence deux secondes après la mesure, puis 63 ms à l'allumage du Wi-Fi). Un relevé
 * presque vide, une fois le flux parti, le dit ; la mesure est redemandée quand l'anneau est de nouveau à
 * moitié plein. Pas quand c'est la sortie audio de la radio qui s'était arrêtée (codec relancé pour une station
 * qui n'est pas à 48 kHz) : le retard revient alors de lui-même, et la mesure aurait fait taire le poste pour
 * rien six secondes après chaque changement de station (relecture du 29/12/2026). */
#define SPK_PRIMED 2048u
#define SPK_DRY 256u
static bool peer_primed, peer_dry;
static TickType_t peer_dry_at;

static void peer_dry_watch(void)
{
    if (!st.peer_spk || !btctl_speaker_on()) {
        peer_primed = peer_dry = false;
        return;
    }
    if (st.spk_fill >= SPK_PRIMED) {
        if (peer_dry) {
            peer_dry = false;
            uint32_t ms = (uint32_t)(xTaskGetTickCount() - peer_dry_at) * portTICK_PERIOD_MS;
            if (btspk_dry_age_ms() > ms + 1000u)
                duoctl_disturbed(ms, "le module a manqué de son");
        }
        peer_primed = true;
    } else if (peer_primed && !peer_dry && st.spk_fill <= SPK_DRY) {
        peer_dry = true;
        peer_dry_at = xTaskGetTickCount();
    }
}

static TickType_t down_since;     /* la liaison est absente depuis ce tick */
static uint8_t stuck_resets;      /* relances du modem depuis la dernière liaison établie */

static void link_down(void)
{
    down_since = xTaskGetTickCount();
    st.up = false;
    st.have_prev = false;
    st.audio_hot = st.data_hot = st.phone_hot = false;
    st.peer_bad_valid = false;
    st.peer_spk = false;
    jrnlink_link(false);
    btctl_link(false);
    replay_link_up(false);
    wifictl_link(false);
    bugctl_link(false);
    majauto_link(false);
}

static void link_failed(void)
{
    jrnlink_lost();     /* le sort du dernier paquet ne sera pas connu */
    st.have_prev = false;
    st.spk_inflight = 0;
    st.audio_hot = st.data_hot = st.phone_hot = false;
    if (++st.fails == LOST_AFTER && st.up) {
        LOGW("bt", "liaison perdue");
        link_down();
    }
    /* Liaison absente : essayer l'autre attribution de MISO et de PRÊT, une dizaine d'échecs
     * plus tard (une seconde au repos). Pas pendant un essai de débit, qui fige la configuration. */
    if (!st.up && !test.on && st.fails % 10 == 0)
        set_roles(roles == MISO_ON_D12 ? MISO_ON_D3 : MISO_ON_D12);
}

/* Trames que le modem attendra dans `soon_ms` pour retrouver cette avance : son dernier relevé, plus ce
 * qu'on lui a mis depuis et que ce relevé ne compte pas (le paquet d'alors, et celui qui est en route
 * pendant un échange), moins ce qu'il aura joué d'ici là */
static uint32_t spk_need_in(uint32_t soon_ms)
{
    uint32_t have = (uint32_t)st.spk_fill + st.spk_inflight + st.spk_sent;
    uint32_t ms = (uint32_t)(xTaskGetTickCount() - st.spk_at) * portTICK_PERIOD_MS;
    if (ms > 1000u)
        ms = 1000u;             /* relevé ancien (enceinte revenue après des jours) : tout est joué */
    uint32_t played = (ms + soon_ms) * 441u / 10u;
    have = have > played ? have - played : 0;
    return have < BTSPK_PEER_AHEAD ? BTSPK_PEER_AHEAD - have : 0;
}

/* … et maintenant, au moment de faire un paquet : plus rien n'est en route */
static uint32_t spk_need(void)
{
    return spk_need_in(0);
}

/* Le son se convertit pendant que le paquet passe sur le bus.
 *
 * Un échange occupe le bus 2,6 ms, pendant lesquelles cette tâche ne faisait qu'attendre. Les deux
 * conversions de fréquence, elles, se faisaient à la suite : celle du son de l'enceinte avant l'échange
 * (48 → 44,1 kHz, btspk.c), celle du son du téléphone après (44,1 → 48 kHz, btaudio.c). Enceinte et
 * téléphone ensemble, cœur à 200 MHz, un tour durait ainsi près de 6 ms pour 240 trames, soit moins de son
 * par seconde qu'il ne s'en joue : le module manquait de son pour l'enceinte, celui du téléphone débordait
 * chez lui, et tout ce qui ralentit le calcul (l'écran qui se redessine) empirait les coupures (poste du
 * 28/12/2026). Les deux conversions se font maintenant pendant l'échange, sur deux tampons à part :
 *   - le son du téléphone reçu par un paquet est mis de côté, et converti pendant l'échange suivant (ou
 *     tout de suite, si la tâche s'apprête à attendre) ;
 *   - le son de l'enceinte du paquet suivant est préparé pendant l'échange en cours : ce que le modem
 *     demandera dans 3 ms. Le paquet le prend tel quel, et ne convertit sur place que ce qui manque.
 * Un tour ne dure plus que le temps de l'échange : la liaison porte presque deux fois le son joué.
 *
 * Deux règles tiennent le son préparé à sa place dans le flux (relecture du 28/12/2026, sur un banc qui joint
 * le vrai btlink.c au vrai btspk.c : tests/btveille, test_son) :
 *   - on ne prépare que si le paquet en route portait du son. Quand le modem ne demande plus rien (liaison
 *     Bluetooth bloquée, son suspendu pendant qu'un téléphone se relie), préparer quand même ferait croire à
 *     la conversion qu'il demande toujours : elle ne repartirait pas comme au départ à la reprise, et le
 *     retard vers l'enceinte restait jusqu'à 130 ms trop long pendant une minute ;
 *   - ce qui est préparé est la suite exacte du flux : il attend le paquet qui le prendra, aussi longtemps
 *     qu'il faut, et n'est jeté que si la conversion repart comme au départ (btspk_restarting), parce qu'il
 *     date alors d'avant ce nouveau départ. Le jeter au bout de 20 ms, comme d'abord écrit, ôtait 3 ms de son
 *     à chaque blocage. */
#define STAGE_SOON_MS 3u        /* le paquet suivant part dans ce délai, au plus tôt */
static int16_t phone_pend[BL_PCM_MAX_FRAMES * 2];
static uint32_t pend_n, pend_rate;
static int16_t spk_stage[BL_PCM_MAX_FRAMES * 2];
static uint32_t stage_n;

static void phone_flush(void)
{
    uint32_t n = pend_n;
    if (!n)
        return;
    pend_n = 0;
    btaudio_feed(phone_pend, n, pend_rate);
}

static bool spk_serving(void)
{
    return st.peer_spk && btctl_speaker_on() && !test.on && !fwupdate_active() && !sons_rx_active();
}

/* Pendant un échange, ou pendant la pause qui précède un paquet plein : le son de l'enceinte pour le paquet
 * suivant, qui partira dans `soon_ms` au plus tôt */
static void stage_fill(uint32_t soon_ms)
{
    if (!spk_serving() || !st.spk_sent)
        return;                 /* (le modem ne demandait rien au dernier paquet : on ne devance pas sa demande) */
    uint32_t need = spk_need_in(soon_ms), want = need > BL_PCM_MAX_FRAMES ? BL_PCM_MAX_FRAMES : need;
    if (stage_n >= want)
        return;
    btspk_peer_need(need);      /* comme avant chaque demande de son (btspk.h) */
    stage_n += btspk_produce(spk_stage + 2u * stage_n, want - stage_n);
}

/* Au moment de faire un paquet : `want` trames pour l'enceinte, celles qui sont prêtes d'abord. Rend leur
 * nombre. Appelée aussi quand le modem ne demande rien : la conversion doit le savoir (btspk_produce). */
static uint32_t stage_take(int16_t *dst, uint32_t want)
{
    if (stage_n && btspk_restarting())
        stage_n = 0;            /* la conversion repart comme au départ : ce son-là date d'avant */
    uint32_t n = stage_n < want ? stage_n : want;
    if (n) {
        memcpy(dst, spk_stage, n * 4u);
        stage_n -= n;
        if (stage_n)
            memmove(spk_stage, spk_stage + 2u * n, stage_n * 4u);
    }
    if (n < want || !want)
        n += btspk_produce(dst + 2u * n, want - n);
    return n;
}

/* Le bus ne travaille que pour porter du son : un échange quand un paquet plein est dû, pas avant.
 * La boucle enchaînait les échanges sans pause, près de la moitié à vide, et le bus brouille la
 * réception du DAB+ tout le temps qu'il travaille (bus_pins()). Rend les millisecondes à attendre :
 * le temps que le modem ait joué de quoi recevoir un paquet plein, ou, si la radio n'avait pas le
 * son demandé, le temps qu'il lui en arrive. Jamais plus de 6 ms : l'avance du modem en vaut 93. */
static uint8_t spk_pause(void)
{
    if (st.spk_short)
        return 3;
    uint32_t need = spk_need();
    if (need >= BL_PCM_MAX_FRAMES)
        return 0;
    return (uint8_t)(((BL_PCM_MAX_FRAMES - need) * 10u + 440u) / 441u);
}

/* La page du modem lit le journal pendant que l'enceinte joue : un paquet sur deux lui est laissé,
 * tant que le modem garde 70 ms de son d'avance. Sans enceinte, la zone PCM est libre. */
static bool log_last;

static bool spk_yields(void)
{
    return jrnlink_active() && !log_last && (uint32_t)st.spk_fill + st.spk_sent >= 3072u;
}

/* Un échange de paquets. Retourne true si le paquet de l'ESP32 est correct. */
static bool exchange(void)
{
    bl_header_t *h = (bl_header_t *)tx_buf;
    memset(tx_buf, 0, BL_PACKET_SIZE);
    h->seq = ++st.tx_seq;
    h->ack = st.rx_seq;
    h->rx_bad = (uint16_t)st.miso_bad;
    if (test.on) {
        h->flags = BL_FLAG_TEST;
        h->frames = BL_PCM_MAX_FRAMES;
        bl_test_pattern(tx_buf, h->seq);
    } else if (fwupdate_active() || sons_rx_active()) {
        /* Mise à jour, ou son de l'utilisateur, en cours de réception : dire au modem où on en est
         * du fichier */
        h->flags = BL_FLAG_FILE;
        bl_set_offset(h, fwupdate_active() ? fwupdate_offset() : sons_rx_offset());
    } else if (st.peer_spk && btctl_speaker_on() && !spk_yields()) {
        /* Son de la radio pour l'enceinte : de quoi garder ~93 ms d'avance chez le modem */
        uint32_t want = spk_need();
        btspk_peer_need(want);      /* au départ, la conversion met de côté ce que le modem va prendre d'un coup */
        if (want > BL_PCM_MAX_FRAMES)
            want = BL_PCM_MAX_FRAMES;
        /* (la place libre est celle de son relevé : ce qu'il a joué depuis est une marge) */
        if (want + st.spk_sent > st.spk_space)
            want = st.spk_space > st.spk_sent ? st.spk_space - st.spk_sent : 0;
        h->flags = BL_FLAG_SPK;
        h->rate = BL_RATE_44100;
        h->frames = (uint8_t)stage_take((int16_t *)(tx_buf + BL_PCM_OFFSET), want);
        st.spk_short = h->frames < want;
    }
    /* Morceau du journal demandé par la page du modem : dans un paquet dont la zone PCM est libre */
    log_last = !h->flags && st.up && jrnlink_fill(tx_buf + BL_PCM_OFFSET, h->seq);
    if (log_last)
        h->flags = BL_FLAG_LOG;
    st.spk_inflight = st.spk_sent;     /* le relevé que cet échange rapporte ne le comptera pas encore */
    st.spk_sent = h->flags & BL_FLAG_SPK ? h->frames : 0;
    if (!(h->flags & BL_FLAG_SPK))
        st.spk_short = false;
    /* Replay : demande de données, dans les champs fill et space, libres dans ce sens */
    uint32_t grant;
    st.data_asked = st.up && !(h->flags & (BL_FLAG_TEST | BL_FLAG_FILE)) && replay_link_grant(&grant);
    if (st.data_asked) {
        h->flags |= BL_FLAG_DATA;
        bl_set_offset(h, grant);
    }
    if (xQueueReceive(out_q, tx_buf + BL_MSG_OFFSET, 0) == pdTRUE)
        h->msg_len = (uint8_t)strnlen((const char *)tx_buf + BL_MSG_OFFSET, BL_MSG_MAX);
    bl_seal(tx_buf);

    xfer_done = xfer_err = false;
    cs(true);
    delay_us(cs_setup_us);
    HAL_StatusTypeDef rc = HAL_SPI_TransmitReceive_DMA(&hspi, tx_buf, rx_buf, BL_PACKET_SIZE);
    bool done = rc == HAL_OK;
    if (done) {
        /* Le paquet passe sur le bus : les conversions du son se font maintenant (ci-dessus). L'interruption
         * de fin d'échange relève CS elle-même : rien ne presse si elles débordent. */
        phone_flush();
        stage_fill(STAGE_SOON_MS);
        done = wait_flag(&xfer_done, &xfer_err, 100);
    }
    if (!done) {
        HAL_SPI_Abort(&hspi);
        ready_rearm();
        cs(false);
        st.xfer_errors++;
        link_failed();
        return false;
    }
    st.packets++;
    /* (l'heure de cet échange, prise avant de traiter ce qu'il porte : un message qui fait écrire plusieurs lignes
     * au journal retient la tâche des dizaines de millisecondes, et le relevé suivant en était daté d'autant
     * trop tard) */
    TickType_t done_at = xTaskGetTickCount();

    if (!bl_check(rx_buf)) {
        if (dump_left) {
            dump_left--;
            char hex[16 * 3 + 1];
            for (int i = 0; i < 16; i++)
                sprintf(hex + 3 * i, "%02x ", rx_buf[i]);
            LOGW("bt", "paquet refusé, début : %s", hex);
        }
        if (st.up || test.on)
            st.miso_bad++;
        link_failed();
        return false;
    }
    const bl_header_t *r = (const bl_header_t *)rx_buf;
    st.fails = 0;
    if (!st.up) {
        st.up = true;
        stuck_resets = 0;
        LOG("bt", "liaison établie, %lu kHz, MISO sur %s, PRÊT sur %s", (unsigned long)(bus_hz() / 1000),
            roles == MISO_ON_D12 ? "D12" : "D3", roles == MISO_ON_D12 ? "D3" : "D12");
        btlink_send("HELLO");
        btctl_link(true);
        replay_link_up(true);
        fwupdate_link_up();
        jrnlink_link(true);
        wifictl_link(true);
        bugctl_link(true);
        majauto_link(true);
    }
    st.rx_seq = r->seq;
    /* L'ESP32 a-t-il bien reçu notre paquet précédent ? */
    bool acked = st.have_prev && r->ack == (uint8_t)(h->seq - 1);
    if (st.have_prev && !acked)
        st.mosi_miss++;
    /* Pour le journal, la preuve doit être sûre : un modem qui ne reçoit plus rien renvoie toujours le
     * même numéro, et nos numéros, sur 8 bits, repassent par lui tous les 256 échanges. Un paquet
     * arrivé fait avancer son acquittement. */
    jrnlink_fate((uint8_t)(h->seq - 1), acked && r->ack != st.peer_ack);
    st.peer_ack = r->ack;
    st.have_prev = true;
    if (st.peer_bad_valid)
        st.peer_bad += (uint16_t)(r->rx_bad - st.peer_bad_last);
    st.peer_bad_last = r->rx_bad;
    st.peer_bad_valid = true;
    if (r->msg_len) {
        char m[BL_MSG_MAX + 1];
        memcpy(m, rx_buf + BL_MSG_OFFSET, r->msg_len);
        m[r->msg_len] = 0;
        on_event(m);
    }
    /* Morceau du fichier en cours : mise à jour ou son de l'utilisateur, chacun ne prend que le sien */
    if ((r->flags & BL_FLAG_FILE) && r->frames) {
        fwupdate_data(bl_get_offset(r), rx_buf + BL_PCM_OFFSET, r->frames * 4u);
        sons_rx_data(bl_get_offset(r), rx_buf + BL_PCM_OFFSET, r->frames * 4u);
    }
    /* Traces du modem, pour le journal */
    if ((r->flags & BL_FLAG_LOG) && !r->frames && !(r->flags & (BL_FLAG_TEST | BL_FLAG_FILE | BL_FLAG_DATA)))
        jrnlink_rx(rx_buf + BL_PCM_OFFSET);
    /* Données du replay : listes et MP3 */
    st.data_hot = (r->flags & BL_FLAG_DATA) && replay_link_receive(rx_buf + BL_PCM_OFFSET);
    /* Son du téléphone : la zone PCM du paquet, mise de côté. Sa conversion se fera pendant l'échange
     * suivant, ou dès que la tâche s'apprête à attendre (phone_flush). */
    if (r->frames && !(r->flags & (BL_FLAG_TEST | BL_FLAG_FILE))) {
        phone_flush();          /* (rien n'attend d'ordinaire : l'échange qui finit l'a pris) */
        memcpy(phone_pend, rx_buf + BL_PCM_OFFSET, r->frames * 4u);
        pend_n = r->frames;
        pend_rate = r->rate == BL_RATE_48000 ? 48000 : 44100;
    }
    /* Le téléphone envoie le son par rafales : entre deux, le modem n'a rien. Pendant un flux on
     * continue d'échanger (toutes les 3 ms quand le paquet était vide) au lieu de retomber à la
     * cadence de repos, qui laissait le son s'accumuler 100 ms chez le modem. */
    /* Les deux sons circulent dans les mêmes paquets : celui du téléphone (zone PCM, `fill`) et,
     * enceinte reliée (BL_FLAG_SPK), la place libre chez le modem pour celui de l'enceinte. */
    st.peer_spk = (r->flags & BL_FLAG_SPK) != 0;
    st.spk_inflight = 0;        /* le relevé de ce paquet compte l'avant-dernier des nôtres */
    if (!(r->flags & (BL_FLAG_TEST | BL_FLAG_FILE))) {
        if (st.peer_spk) {
            st.spk_space = r->space;
            st.spk_fill = (uint16_t)(r->space < BL_SPK_RING_FRAMES ? BL_SPK_RING_FRAMES - r->space : 0);
            /* Ce relevé n'est pas de maintenant : le modem prépare son paquet dès la fin de l'échange
             * précédent (link.c, build_tx), puis attend. Le dater d'ici lui prêterait le son qu'il a
             * joué pendant la pause. */
            st.spk_at = st.xfer_at;
        }
        peer_dry_watch();
        st.xfer_at = done_at;
        /* Son du téléphone dans la demi-seconde. L'échéance n'est comparée à l'heure que tant
         * qu'elle est fraîche : comparée sans cela, une échéance vieille de plus de 2^31 ms (25 jours
         * de marche sans téléphone) redevenait « à venir » pour 25 jours, et la liaison enchaînait
         * les échanges sans pause, au repos comme avec une enceinte. */
        TickType_t now = xTaskGetTickCount();
        if (r->frames || r->fill) {
            st.audio_until = now + pdMS_TO_TICKS(500);
            st.phone_hot = true;
        } else if (st.phone_hot && (int32_t)(now - st.audio_until) >= 0) {
            st.phone_hot = false;
        }
        /* enceinte à nourrir, ou téléphone qui joue : échanges en continu */
        bool spk_hot = st.peer_spk && btctl_speaker_on();
        st.audio_hot = spk_hot || st.phone_hot;
        st.last_empty = r->frames == 0 && !spk_hot;
        /* Enceinte seule à servir (ni son du téléphone, ni journal, ni données du replay dans cet
         * échange) : le prochain attend qu'un paquet plein soit dû */
        st.spk_wait = spk_hot && !st.phone_hot && !log_last && !st.data_hot && !jrnlink_active() ? spk_pause() : 0;
        if (r->frames)
            btaudio_peer_fill(r->fill);
    } else {
        st.audio_hot = false;
        st.phone_hot = false;
        st.spk_wait = 0;
    }
    return true;
}

/* ---------------------------------------------------------------- son d'essai */

/* « bt tone <s> » : un sinus à 44,1 kHz (440 Hz à gauche, 660 Hz à droite, -12 dBFS) déposé
 * comme s'il venait du téléphone. Il éprouve le rééchantillonneur, le passage de la source radio
 * à la source Bluetooth et la régulation d'horloge, sans le modem. */
static void tone_run(uint32_t ms)
{
    static int16_t buf[BL_PCM_MAX_FRAMES * 2];
    LOG("bt", "son d'essai : %lu s", (unsigned long)(ms / 1000));
    TickType_t t0 = xTaskGetTickCount();
    uint32_t made = 0;
    float ph_l = 0, ph_r = 0;
    const float two_pi = 6.2831853f, dl = two_pi * 440.0f / 44100.0f, dr = two_pi * 660.0f / 44100.0f;
    for (;;) {
        uint32_t el = (xTaskGetTickCount() - t0) * portTICK_PERIOD_MS;
        if (el >= ms || req_tone_ms)
            break;
        uint32_t due = (uint32_t)((uint64_t)el * 441u / 10u);   /* trames dues à 44,1 kHz */
        while (made < due) {
            uint32_t n = due - made < BL_PCM_MAX_FRAMES ? due - made : BL_PCM_MAX_FRAMES;
            for (uint32_t i = 0; i < n; i++) {
                buf[2 * i] = (int16_t)(8192.0f * sinf(ph_l));
                buf[2 * i + 1] = (int16_t)(8192.0f * sinf(ph_r));
                if ((ph_l += dl) > two_pi)
                    ph_l -= two_pi;
                if ((ph_r += dr) > two_pi)
                    ph_r -= two_pi;
            }
            btaudio_feed(buf, n, 44100);
            made += n;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    LOG("bt", "son d'essai terminé : %lu trames", (unsigned long)made);
}

/* ---------------------------------------------------------------- essai de débit */

static void test_start(uint32_t ms, uint16_t div, bool blind)
{
    test.blind = blind;
    test.saved_div = st.div;
    if (div && !set_div(div))
        LOG("bt", "diviseur %u refusé (4, 8, 16, 32, 64, 128, 256)", div);
    test.packets = st.packets;
    test.miso_bad = st.miso_bad;
    test.mosi_miss = st.mosi_miss;
    test.peer_bad = st.peer_bad;
    test.ready_timeouts = st.ready_timeouts;
    test.xfer_errors = st.xfer_errors;
    test.t0 = xTaskGetTickCount();
    test.end = test.t0 + pdMS_TO_TICKS(ms);
    test.on = true;
    LOG("bt", "essai%s : %lu s à %lu kHz", blind ? " à l'aveugle (sans PRÊT)" : "", (unsigned long)(ms / 1000),
        (unsigned long)(bus_hz() / 1000));
}

static void test_finish(void)
{
    uint32_t ms = (xTaskGetTickCount() - test.t0) * portTICK_PERIOD_MS;
    uint32_t n = st.packets - test.packets;
    uint32_t pps = ms ? n * 1000u / ms : 0;
    test.on = false;
    LOG("bt", "essai terminé : %lu.%lu s à %lu kHz, %lu paquets (%lu par seconde), %lu kbit/s de son par sens",
        (unsigned long)(ms / 1000), (unsigned long)(ms % 1000 / 100), (unsigned long)(bus_hz() / 1000),
        (unsigned long)n, (unsigned long)pps, (unsigned long)(pps * BL_PCM_BYTES * 8u / 1000u));
    LOG("bt", "erreurs : ESP32 → radio %lu, radio → ESP32 %lu (compteur de l'ESP32 : %lu), prêt manqué %lu, "
              "transferts échoués %lu",
        (unsigned long)(st.miso_bad - test.miso_bad), (unsigned long)(st.mosi_miss - test.mosi_miss),
        (unsigned long)(st.peer_bad - test.peer_bad), (unsigned long)(st.ready_timeouts - test.ready_timeouts),
        (unsigned long)(st.xfer_errors - test.xfer_errors));
    set_div(test.saved_div);
}

/* ---------------------------------------------------------------- tâche */

/* RST de l'ESP32 (D7, PJ0), drain ouvert : à la masse, il est éteint */
static void modem_rst(bool hold)
{
    HAL_GPIO_WritePin(GPIOJ, GPIO_PIN_0, hold ? GPIO_PIN_RESET : GPIO_PIN_SET);
}

static void reset_modem(void)
{
    LOG("bt", "reset de l'ESP32");
    modem_rst(true);
    vTaskDelay(pdMS_TO_TICKS(20));
    modem_rst(false);
    ready_rearm();
    st.have_prev = false;
    st.peer_bad_valid = false;
}

/* Veille : éteint le modem et le garde éteint jusqu'à btlink_resume(). Pendant ce temps la tâche ne
 * fait aucun échange, y compris quand le RTC réveille la radio un instant. La broche RST garde son
 * niveau en mode Stop. */
static void modem_sleep(void)
{
    if (st.up) {
        /* Couper le Bluetooth d'abord : le téléphone et l'enceinte voient une déconnexion normale,
         * au lieu d'attendre l'expiration de la liaison radio */
        TickType_t t0 = xTaskGetTickCount();
        bt_off_seen = false;
        btlink_send("BT OFF");
        while (want_sleep && st.up && !bt_off_seen && xTaskGetTickCount() - t0 < pdMS_TO_TICKS(BT_OFF_MS)) {
            if (wait_flag(&ready_edge, NULL, 5) || ready_level())
                exchange();
            else
                link_failed();
            vTaskDelay(pdMS_TO_TICKS(BT_OFF_POLL_MS));
        }
        if (want_sleep && !bt_off_seen)
            LOGW("bt", "le modem n'a pas confirmé l'arrêt du Bluetooth");
    }
    modem_rst(true);
    link_down();
    btctl_tick();            /* plus d'enceinte : le haut-parleur du poste est rétabli */
    xQueueReset(out_q);      /* ces commandes s'adressaient au modem d'avant */
    st.fails = 0;
    LOG("bt", "modem en veille");
    /* Au moins 20 ms de reset, même si la veille est annulée entre-temps : son Bluetooth est peut-être
     * déjà coupé, il doit redémarrer */
    vTaskDelay(pdMS_TO_TICKS(20));
    asleep = true;
    while (want_sleep)
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    asleep = false;
    modem_rst(false);
    ready_rearm();
    down_since = xTaskGetTickCount();
    stuck_resets = 0;
    LOG("bt", "modem rallumé");
}

/* Mesure des broches par l'ESP32 : SCK et MOSI relâchées, CS qui bat à 100 Hz pour le lui
 * signaler, puis reset de l'ESP32, qui mesure ses broches en démarrant et l'écrit sur sa
 * console. Le résultat revient aussi par la liaison (événement PROBE) si elle fonctionne. */
static void probe_modem(void)
{
    LOG("bt", "mesure des broches : SCK et MOSI relâchées, reset de l'ESP32");
    bus_pins(false);
    modem_rst(true);
    for (int i = 0; i < 400; i++) {
        if (i == 4)
            modem_rst(false);
        cs(i & 1);
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    bus_pins(true);
    ready_rearm();
    st.have_prev = false;
    st.peer_bad_valid = false;
    LOG("bt", "mesure terminée : résultat sur la console de l'ESP32");
}

static void link_task(void *arg)
{
    (void)arg;
    hw_init();
    down_since = xTaskGetTickCount();
    TickType_t next_poll = xTaskGetTickCount();
    for (;;) {
        if (want_sleep) {
            modem_sleep();
            next_poll = xTaskGetTickCount();
        }
        if (req_reset) {
            req_reset = false;
            reset_modem();
        }
        if (req_probe) {
            req_probe = false;
            probe_modem();
        }
        rate_poll();
        adv_poll();
        if (req_tone_ms) {
            uint32_t ms = req_tone_ms;
            req_tone_ms = 0;
            tone_run(ms);
        }
        if (req_div) {
            if (!set_div(req_div))
                LOG("bt", "diviseur %u refusé (4, 8, 16, 32, 64, 128, 256)", req_div);
            else
                LOG("bt", "horloge %lu kHz", (unsigned long)(bus_hz() / 1000));
            req_div = 0;
        }
        if (req_test_ms && !test.on) {
            test_start(req_test_ms, req_test_div, req_test_blind);
            req_test_ms = 0;
        }

        /* Modem muet depuis 30 s alors que la radio est éveillée : bloqué, ou parti sur le mauvais
         * bus. Rien d'autre ne le relancerait avant la prochaine veille : un reset, trois fois au
         * plus. Pour une version du modem à l'essai, ce reset ramène l'ancienne, et c'est voulu. */
        if (!st.up && !test.on && stuck_resets < MODEM_STUCK_TRIES &&
            xTaskGetTickCount() - down_since > pdMS_TO_TICKS(MODEM_STUCK_MS)) {
            stuck_resets++;
            LOGW("bt", "modem muet depuis %d s : relance %u sur %u", MODEM_STUCK_MS / 1000, stuck_resets, MODEM_STUCK_TRIES);
            reset_modem();
            down_since = xTaskGetTickCount();
        }
        fwupdate_poll(st.up);
        sons_poll();
        jrnlink_poll();
        btctl_tick();
        replay_link_poll();
        wifictl_poll();
        bugctl_poll();
        if (!test.on && !st.audio_hot && !st.data_hot && !fwupdate_active() && !sons_rx_active() && !jrnlink_active()) {
            /* Au repos : un échange par période, ou dès qu'une commande attend */
            TickType_t now = xTaskGetTickCount();
            /* (une échéance à plus d'une période d'ici est une vieille échéance, d'avant un long
             * flux : on ne l'attend pas) */
            TickType_t left = next_poll - now;
            phone_flush();
            if ((int32_t)left > 0 && left <= pdMS_TO_TICKS(POLL_MS) && !uxQueueMessagesWaiting(out_q)) {
                ulTaskNotifyTake(pdTRUE, left);
                continue;
            }
            next_poll = xTaskGetTickCount() + pdMS_TO_TICKS(st.data_asked ? DATA_POLL_MS : POLL_MS);
        }

        /* L'ESP32 signale qu'il attend un paquet par un front descendant de PRÊT. Sans front
         * dans le délai (premier échange, front manqué), le niveau fait foi. */
        if (test.on && test.blind) {
            vTaskDelay(pdMS_TO_TICKS(5));
            exchange();
        } else if (!wait_flag(&ready_edge, NULL, test.on ? 20 : 5) && !ready_level()) {
            if (st.up || test.on)
                st.ready_timeouts++;
            link_failed();
        } else {
            exchange();
        }
        /* (avant d'attendre : le son du téléphone mis de côté part vers la sortie audio) */
        if (st.audio_hot && st.last_empty && !test.on) {
            phone_flush();
            vTaskDelay(pdMS_TO_TICKS(3));
        } else if (st.audio_hot && st.spk_wait && !test.on) {
            phone_flush();
            stage_fill(st.spk_wait);            /* le prochain échange attend qu'un paquet plein soit dû */
            /* Une commande à envoyer abrège l'attente. Le front de PRÊT du modem, qui réveille aussi
             * cette tâche, ne l'abrège pas : il est déjà noté dans ready_edge. */
            TickType_t until = xTaskGetTickCount() + pdMS_TO_TICKS(st.spk_wait);
            while (!uxQueueMessagesWaiting(out_q)) {
                TickType_t left = until - xTaskGetTickCount();
                if ((int32_t)left <= 0)
                    break;
                ulTaskNotifyTake(pdTRUE, left);
            }
        }

        if (test.on && (int32_t)(xTaskGetTickCount() - test.end) >= 0)
            test_finish();
    }
}

/* ---------------------------------------------------------------- API */

void btlink_init(void)
{
    out_q = xQueueCreate(8, BL_MSG_MAX);
    xTaskCreate(link_task, "btlink", 1536, NULL, 4, &task);
}

bool btlink_send(const char *text)
{
    char m[BL_MSG_MAX] = {0};
    snprintf(m, sizeof m, "%s", text);
    if (xQueueSend(out_q, m, 0) != pdTRUE)
        return false;
    xTaskNotifyGive(task);
    return true;
}

bool btlink_suspend(void)
{
    /* Mode mise à jour : le modem reçoit peut-être son propre micrologiciel par Wi-Fi, ou attend
     * la confirmation du nouveau. Le couper abandonnerait la mise à jour. power_poll() n'endort pas
     * la radio dans ce mode ; ceci couvre la commande « sleep » de la console. */
    if (!want_sleep && (fwupdate_hold() || sons_rx_active()))
        return true;
    if (!want_sleep) {
        want_sleep = true;
        xTaskNotifyGive(task);
    }
    return asleep;
}

void btlink_resume(void)
{
    if (!want_sleep)
        return;
    want_sleep = false;
    xTaskNotifyGive(task);
}

void btlink_stats_text(char *buf, size_t size)
{
    unsigned long errors = st.miso_bad + st.mosi_miss + st.xfer_errors;
    snprintf(buf, size, "%lu paquets, %lu erreur%s", (unsigned long)st.packets, errors, errors > 1 ? "s" : "");
}

void btlink_shell(const char *sub, const char *arg1, const char *rest)
{
    if (!sub || !strcmp(sub, "status")) {
        printf("bt : liaison %s, %lu kHz (100 MHz / %u), MISO sur %s, PRÊT sur %s : %s, modem « %s »\n",
               st.up ? "établie" : "absente", (unsigned long)(bus_hz() / 1000), st.div,
               roles == MISO_ON_D12 ? "D12" : "D3", roles == MISO_ON_D12 ? "D3" : "D12",
               ready_level() ? "bas (prêt)" : "haut", st.hello);
        printf("paquets %lu  |  erreurs : ESP32 → radio %lu, radio → ESP32 %lu (compteur de l'ESP32 : %lu), "
               "prêt manqué %lu, transferts échoués %lu\n",
               (unsigned long)st.packets, (unsigned long)st.miso_bad, (unsigned long)st.mosi_miss,
               (unsigned long)st.peer_bad, (unsigned long)st.ready_timeouts, (unsigned long)st.xfer_errors);
        btaudio_stats_t a;
        btaudio_stats(&a);
        printf("son : %s, flux %lu Hz, %lu trames reçues, tampon %lu, jetées %lu, coupures %lu, avance visée %lu ms, "
               "sautées %lu\n"
               "      depuis le début du flux : niveau le plus bas %lu ms, plus long intervalle %lu ms, "
               "modem jusqu'à %lu trames\n",
               a.active ? "source Bluetooth" : "pas de flux", (unsigned long)a.rate, (unsigned long)a.in_frames,
               (unsigned long)a.level, (unsigned long)a.dropped, (unsigned long)a.underruns, (unsigned long)a.target_ms,
               (unsigned long)a.trimmed,
               (unsigned long)(a.min_level / 48u), (unsigned long)a.max_gap_ms, (unsigned long)a.peer_max);
        btctl_status_t c;
        btctl_get(&c);
        btspk_stats_t k;
        btspk_stats(&k);
        printf("téléphone : %s%s%s  |  enceinte : %s%s%s",
               c.phone ? c.phone_name : "aucun", c.phone && c.phone_playing ? " (en lecture)" : "",
               c.scanning ? "  |  recherche en cours" : "",
               c.speaker == BTCTL_SPK_ON ? "reliée, " : c.speaker == BTCTL_SPK_CONNECTING ? "connexion, " : "aucune",
               c.speaker != BTCTL_SPK_NONE ? c.speaker_name : "", "");
        if (k.on)
            printf(", %lu trames envoyées, avance %lu ms, correction %ld ppm, perdues %lu, modem %u en attente",
                   (unsigned long)k.out_frames, (unsigned long)(k.level / 48u), (long)k.ppm,
                   (unsigned long)k.overruns, st.spk_fill);
        printf("\n");
    } else if (!strcmp(sub, "test") || !strcmp(sub, "blind")) {
        int s = arg1 ? atoi(arg1) : 10;
        req_test_blind = sub[0] == 'b';
        req_test_div = rest ? (uint16_t)atoi(rest) : 0;
        req_test_ms = (uint32_t)(s < 1 ? 1 : s > 3600 ? 3600 : s) * 1000u;
        xTaskNotifyGive(task);
    } else if (!strcmp(sub, "speed") && arg1) {
        req_div = (uint16_t)atoi(arg1);
        xTaskNotifyGive(task);
    } else if (!strcmp(sub, "send") && arg1) {
        char m[BL_MSG_MAX];
        snprintf(m, sizeof m, "%s%s%s", arg1, rest ? " " : "", rest ? rest : "");
        if (!btlink_send(m))
            printf("file pleine\n");
    } else if (!strcmp(sub, "cs") && arg1) {
        cs_setup_us = (uint16_t)atoi(arg1);
        printf("CS : %u us avant l'horloge\n", cs_setup_us);
    } else if (!strcmp(sub, "dump")) {
        dump_left = arg1 ? (uint8_t)atoi(arg1) : 3;
    } else if (!strcmp(sub, "rate")) {
        req_rate = true;
        xTaskNotifyGive(task);
    } else if (!strcmp(sub, "tone")) {
        req_tone_ms = (uint32_t)(arg1 && atoi(arg1) > 0 ? atoi(arg1) : 5) * 1000u;
        xTaskNotifyGive(task);
    } else if (!strcmp(sub, "probe")) {
        req_probe = true;
        xTaskNotifyGive(task);
    } else if (!strcmp(sub, "reset")) {
        req_reset = true;
        xTaskNotifyGive(task);
    } else {
        printf("bt [status] | bt test <secondes> [diviseur] | bt speed <diviseur> | bt send <commande> | bt reset\n"
               "bt cs <us avant l'horloge> | bt dump [n] | bt probe | bt blind <secondes> [diviseur] | bt tone [secondes] | bt rate\n");
    }
}
