#include "usbh_c100.h"

#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "log.h"
#include "task.h"
#include "usbh_core.h"
#include "usbh_ioreq.h"
#include "usbh_pipes.h"

#define C100_VID 0x16C0
#define C100_PID 0x05DC

typedef struct {
    uint8_t in_pipe, out_pipe;
    uint8_t in_ep, out_ep;
    uint16_t in_mps, out_mps;
} c100_handle_t;

static USBH_HandleTypeDef host;
static c100_handle_t c100;
static volatile bool active;
static char product[32];
static bool powered;

static USBH_StatusTypeDef class_init(USBH_HandleTypeDef *phost)
{
    uint8_t itf = USBH_FindInterface(phost, 0xFF, 0xFF, 0xFF);
    if (itf == 0xFF || itf >= USBH_MAX_NUM_INTERFACES)
        return USBH_FAIL;
    if (phost->device.DevDesc.idVendor != C100_VID || phost->device.DevDesc.idProduct != C100_PID) {
        LOGW("usb", "périphérique %04x:%04x non pris en charge", phost->device.DevDesc.idVendor,
            phost->device.DevDesc.idProduct);
        return USBH_FAIL;
    }
    USBH_SelectInterface(phost, itf);
    USBH_InterfaceDescTypeDef *id = &phost->device.CfgDesc.Itf_Desc[itf];
    memset(&c100, 0, sizeof c100);
    for (unsigned i = 0; i < id->bNumEndpoints && i < USBH_MAX_NUM_ENDPOINTS; i++) {
        USBH_EpDescTypeDef *ep = &id->Ep_Desc[i];
        if ((ep->bmAttributes & 3) != USB_EP_TYPE_BULK)
            continue;
        if (ep->bEndpointAddress & 0x80) {
            c100.in_ep = ep->bEndpointAddress;
            c100.in_mps = ep->wMaxPacketSize;
        } else {
            c100.out_ep = ep->bEndpointAddress;
            c100.out_mps = ep->wMaxPacketSize;
        }
    }
    if (!c100.in_ep || !c100.out_ep)
        return USBH_FAIL;

    c100.out_pipe = USBH_AllocPipe(phost, c100.out_ep);
    c100.in_pipe = USBH_AllocPipe(phost, c100.in_ep);
    USBH_OpenPipe(phost, c100.out_pipe, c100.out_ep, phost->device.address, phost->device.speed, USB_EP_TYPE_BULK,
                  c100.out_mps);
    USBH_OpenPipe(phost, c100.in_pipe, c100.in_ep, phost->device.address, phost->device.speed, USB_EP_TYPE_BULK,
                  c100.in_mps);
    USBH_LL_SetToggle(phost, c100.in_pipe, 0);
    USBH_LL_SetToggle(phost, c100.out_pipe, 0);
    LOG("usb", "dongle C100 : EP %02x/%02x, %u octets, vitesse %u", c100.out_ep, c100.in_ep, c100.in_mps,
        phost->device.speed);
    return USBH_OK;
}

static USBH_StatusTypeDef class_deinit(USBH_HandleTypeDef *phost)
{
    active = false;
    if (c100.in_pipe) {
        USBH_ClosePipe(phost, c100.in_pipe);
        USBH_FreePipe(phost, c100.in_pipe);
    }
    if (c100.out_pipe) {
        USBH_ClosePipe(phost, c100.out_pipe);
        USBH_FreePipe(phost, c100.out_pipe);
    }
    memset(&c100, 0, sizeof c100);
    return USBH_OK;
}

/* Pas de requête de classe : on signale tout de suite que le dongle est prêt */
static USBH_StatusTypeDef class_requests(USBH_HandleTypeDef *phost)
{
    phost->pUser(phost, HOST_USER_CLASS_ACTIVE);
    return USBH_OK;
}

static USBH_StatusTypeDef class_process(USBH_HandleTypeDef *phost)
{
    (void)phost;
    return USBH_OK;
}

/* Appelé à chaque SOF par la pile : obligatoire (pointeur non testé) */
static USBH_StatusTypeDef class_sof(USBH_HandleTypeDef *phost)
{
    (void)phost;
    return USBH_OK;
}

static USBH_ClassTypeDef c100_class = {
    "C100", 0xFF, class_init, class_deinit, class_requests, class_process, class_sof, NULL,
};

static void user_cb(USBH_HandleTypeDef *phost, uint8_t id)
{
    switch (id) {
    case HOST_USER_SELECT_CONFIGURATION:
        break;
    case HOST_USER_CLASS_ACTIVE:
        memcpy(product, phost->device.Data, sizeof product - 1);
        active = true;
        LOG("usb", "dongle prêt");
        break;
    case HOST_USER_DISCONNECTION:
        active = false;
        LOGW("usb", "dongle débranché");
        break;
    case HOST_USER_CONNECTION:
        LOG("usb", "connexion");
        break;
    case HOST_USER_UNRECOVERED_ERROR:
        LOGE("usb", "erreur USB non récupérable, redémarrage de l'hôte");
        active = false;
        USBH_ReEnumerate(phost);
        break;
    default:
        break;
    }
}

/* ---- Circuit USB3320 ----
 *
 * Sur la Discovery (schéma MB1248 D04, feuille 15), la broche de remise à zéro du circuit (RESETB) ne tient
 * qu'à un tirage vers le 3,3 V : le pont SB30, qui la relierait au reset de la carte, est ouvert. Un
 * redémarrage du STM32 (mise à jour, chien de garde, erreur) laisse donc le circuit dans l'état où il
 * était ; seule une coupure de courant le remet à zéro. Or c'est lui qui allume le 5 V du port : sa sortie
 * CPEN commande l'interrupteur STMPS2151. Poste du 01/01/2027, après une mise à jour : 5 V demandé par le
 * cœur (PPWR), absent sur le port, récepteur invisible malgré trois relances, jusqu'à ce qu'on débranche le
 * poste. Même chose le 26/12/2026 après les redémarrages d'un changement de fréquence.
 *
 * On ne peut que lui parler : ses registres (norme ULPI) se lisent et s'écrivent par le registre GPVNDCTL
 * du cœur, au décalage 0x34. Il existe dans le cœur Synopsys, ST ne le documente pas ; son modérateur en
 * donne l'usage pour ce même circuit. Chaque accès est borné à quelques millisecondes : s'il ne répond
 * pas, on le dit et on continue comme avant. */
#define ULPI_VND (*(volatile uint32_t *)(USB1_OTG_HS_PERIPH_BASE + 0x34u))
#define ULPI_VND_WR (1u << 22)
#define ULPI_VND_NEW (1u << 25)
#define ULPI_VND_BUSY (1u << 26)
#define ULPI_VND_DONE (1u << 27)

/* Registres ULPI : adresse de lecture et d'écriture entière ; +1 met des bits à 1, +2 les met à 0 */
#define ULPI_FUNC 0x04u      /* Function Control : XcvrSelect, TermSelect, OpMode, Reset (bit 5), SuspendM */
#define ULPI_IFACE 0x07u     /* Interface Control */
#define ULPI_OTG 0x0Au       /* OTG Control : tirages, DrvVbus (bit 5), DrvVbusExternal (bit 6, sortie CPEN) */
#define ULPI_INT_RISE 0x0Du
#define ULPI_INT_FALL 0x10u
#define ULPI_STATUS 0x13u    /* lecture seule : VbusValid (bit 1), SessValid (bit 2), IdGnd (bit 4) */
#define ULPI_DEBUG 0x15u     /* lecture seule : état des deux fils */
#define ULPI_FUNC_RESET 0x20u
#define ULPI_OTG_VBUS 0x60u  /* DrvVbus + DrvVbusExternal */
#define ULPI_VBUS_VALID 0x02u

/* Valeurs de mise sous tension (fiche du USB3320, tableau des registres) */
#define ULPI_FUNC_POR 0x41u
#define ULPI_IFACE_POR 0x00u
#define ULPI_OTG_POR 0x06u
#define ULPI_INT_POR 0x1Fu

/* Lit (val < 0) ou écrit un registre du circuit. Retourne l'octet lu ou écrit, -1 sans réponse. Le cœur
 * USB doit être initialisé (USBH_Init) et recevoir l'horloge de 60 MHz du circuit. */
static int ulpi(uint8_t addr, int val)
{
    TickType_t t0 = xTaskGetTickCount();
    while (ULPI_VND & ULPI_VND_BUSY)
        if (xTaskGetTickCount() - t0 > pdMS_TO_TICKS(5))
            return -1;
    ULPI_VND = ((uint32_t)addr << 16) | ULPI_VND_NEW | (val >= 0 ? ULPI_VND_WR | ((uint32_t)val & 0xFFu) : 0u);
    (void)ULPI_VND;     /* l'écriture est faite avant de guetter la fin */
    t0 = xTaskGetTickCount();
    for (;;) {
        uint32_t v = ULPI_VND;
        if ((v & (ULPI_VND_DONE | ULPI_VND_BUSY)) == ULPI_VND_DONE)
            return val >= 0 ? val : (int)(v & 0xFFu);
        if (xTaskGetTickCount() - t0 > pdMS_TO_TICKS(5))
            return -1;
    }
}

/* Le cœur USB est initialisé et reçoit son horloge : sinon chaque accès attendrait 5 ms pour rien */
static bool phy_reachable(void)
{
    const HCD_HandleTypeDef *h = host.pData;
    return h && h->State != HAL_HCD_STATE_ERROR;
}

static const char *hex2(char b[3], int v)
{
    if (v < 0)
        return "--";
    snprintf(b, 3, "%02x", (unsigned)v & 0xFFu);
    return b;
}

/* Les registres du circuit en une ligne */
static void phy_text(char *out, size_t size)
{
    int f = phy_reachable() ? ulpi(ULPI_FUNC, -1) : -1;
    if (f < 0) {
        snprintf(out, size, "registres illisibles (%s)", phy_reachable() ? "GPVNDCTL sans réponse" : "cœur USB arrêté");
        return;
    }
    int i = ulpi(ULPI_IFACE, -1), o = ulpi(ULPI_OTG, -1), st = ulpi(ULPI_STATUS, -1), d = ulpi(ULPI_DEBUG, -1);
    int id[4];
    for (unsigned k = 0; k < 4; k++)
        id[k] = ulpi((uint8_t)k, -1);
    char b[9][3];
    snprintf(out, size, "%s%s:%s%s, fonctions %s, interface %s, OTG %s, état %s, fils %s ; "
             "5 V demandé au circuit %s, vu par lui %s", hex2(b[0], id[1]), hex2(b[1], id[0]), hex2(b[2], id[3]),
             hex2(b[3], id[2]), hex2(b[4], f), hex2(b[5], i), hex2(b[6], o), hex2(b[7], st),
             hex2(b[8], d < 0 ? -1 : d & 3), o < 0 ? "?" : (o & ULPI_OTG_VBUS) == ULPI_OTG_VBUS ? "oui" : "non",
             st < 0 ? "?" : st & ULPI_VBUS_VALID ? "oui" : "non");
}

/* Remet le circuit dans son état de mise sous tension, autant que ses registres le permettent : remise à
 * zéro de sa partie USB (bit Reset, qu'il efface lui-même une fois fini), puis valeurs d'origine des
 * registres, que cette remise à zéro ne touche pas (norme ULPI 1.1, § 4.2). Avant USBH_Start : le cœur n'a
 * encore rien demandé au port. */
static bool phy_reset(void)
{
    if (!phy_reachable() || ulpi(ULPI_FUNC + 1u, ULPI_FUNC_RESET) < 0)
        return false;
    int f = -1;
    TickType_t t0 = xTaskGetTickCount();
    do {
        vTaskDelay(pdMS_TO_TICKS(2));
        f = ulpi(ULPI_FUNC, -1);
    } while ((f < 0 || (f & ULPI_FUNC_RESET)) && xTaskGetTickCount() - t0 < pdMS_TO_TICKS(50));
    bool ok = f >= 0 && !(f & ULPI_FUNC_RESET);
    ok = ulpi(ULPI_FUNC, ULPI_FUNC_POR) >= 0 && ok;
    ok = ulpi(ULPI_IFACE, ULPI_IFACE_POR) >= 0 && ok;
    ok = ulpi(ULPI_OTG, ULPI_OTG_POR) >= 0 && ok;
    ok = ulpi(ULPI_INT_RISE, ULPI_INT_POR) >= 0 && ok;
    ok = ulpi(ULPI_INT_FALL, ULPI_INT_POR) >= 0 && ok;
    return ok;
}

/* 5 V demandé directement au circuit par phy_vbus_check() : le cœur ne le retirerait peut-être pas non plus,
 * c'est donc fait ici à chaque coupure (veille, relance) et refait à chaque rallumage. */
static bool vbus_forced;

static void phy_vbus_force(bool on)
{
    if (vbus_forced && phy_reachable())
        ulpi(on ? ULPI_OTG + 1u : ULPI_OTG + 2u, ULPI_OTG_VBUS);
}

/* Après USBH_Start : le circuit voit-il le 5 V ? Sinon, la demande est faite directement dans son registre,
 * au cas où celle du cœur ne lui serait pas parvenue. */
static void phy_vbus_check(void)
{
    if (!phy_reachable())
        return;
    int s = -1;
    for (unsigned ms = 0; ms < 500; ms += 20) {
        vTaskDelay(pdMS_TO_TICKS(20));
        s = ulpi(ULPI_STATUS, -1);
        if (s >= 0 && (s & ULPI_VBUS_VALID)) {
            LOG("usb", "5 V présent sur le port après %u ms", ms + 20);
            return;
        }
    }
    if (s < 0)
        return;
    int o = ulpi(ULPI_OTG, -1);
    vbus_forced = true;
    phy_vbus_force(true);
    vTaskDelay(pdMS_TO_TICKS(300));
    s = ulpi(ULPI_STATUS, -1);
    LOGW("usb", "5 V absent du port 0,5 s après la demande du cœur (OTG %02x) : demandé au circuit, %s",
         o & 0xFF, s >= 0 && (s & ULPI_VBUS_VALID) ? "il est là" : "toujours absent");
}

void usb_host_init(bool phy_reset_first)
{
    char text[176];
    USBH_Init(&host, user_cb, 0);
    phy_text(text, sizeof text);
    LOG("usb", "circuit USB3320 : %s", text);
    if (phy_reset_first) {
        vbus_forced = false;
        bool ok = phy_reset();
        /* Le 5 V, s'il était resté là, vient d'être retiré : le récepteur reste une seconde hors tension, pour
         * repartir d'une vraie mise sous tension plutôt que d'une coupure de quelques millisecondes */
        vTaskDelay(pdMS_TO_TICKS(1000));
        /* Le cœur repart de zéro face au circuit remis à zéro, dans l'ordre d'une mise sous tension ; la remise
         * à zéro du cœur efface aussi une interruption du port restée en attente */
        USBH_DeInit(&host);
        USBH_LL_DeInit(&host);
        __HAL_RCC_USB1_OTG_HS_FORCE_RESET();
        __HAL_RCC_USB1_OTG_HS_RELEASE_RESET();
        USBH_Init(&host, user_cb, 0);
        phy_text(text, sizeof text);
        LOG("usb", "circuit USB3320 remis à zéro par ses registres (%s) : %s", ok ? "fait" : "réponse incomplète",
            text);
    }
    USBH_RegisterClass(&host, &c100_class);
    USBH_Start(&host);
    powered = true;
    if (phy_reset_first)
        phy_vbus_check();
}

/* Port hors tension : on ne fait plus tourner la pile, qui sinon relancerait le 5 V en
 * traitant la déconnexion. */
void usb_host_poll(void)
{
    if (powered)
        USBH_Process(&host);
}

void usb_host_power(bool on)
{
    if (on == powered)
        return;
    powered = on;
    if (on) {
        USBH_Start(&host);
        phy_vbus_force(true);
    } else {
        active = false;
        USBH_Stop(&host);
        USB_DriveVbus(USB1_OTG_HS, 0);
        phy_vbus_force(false);
    }
}

void usb_host_shutdown(void)
{
    active = false;
    powered = false;
    USBH_Stop(&host);                   /* 5 V coupé, cœur arrêté */
    USB_DriveVbus(USB1_OTG_HS, 0);
    phy_vbus_force(false);              /* avant de couper les horloges du cœur */
    vbus_forced = false;
    USBH_DeInit(&host);
    USBH_LL_DeInit(&host);              /* interruption et horloges coupées */
    __HAL_RCC_USB1_OTG_HS_FORCE_RESET();
    __HAL_RCC_USB1_OTG_HS_RELEASE_RESET();
}

/* Ce que le contrôleur et le circuit USB3320 voient du port : 5 V commandé (PPWR) et présent (ASVLD, donné
 * par le circuit), appareil branché, niveau des deux fils, surintensité. « contrôleur en erreur » : il n'a
 * pas pu s'initialiser, ce qui arrive si le circuit USB ne lui donne plus son horloge de 60 MHz. */
void usb_host_diag(char *out, size_t size)
{
    const USB_OTG_GlobalTypeDef *otg = USB1_OTG_HS;
    uint32_t hprt = *(volatile uint32_t *)(USB1_OTG_HS_PERIPH_BASE + USB_OTG_HOST_PORT_BASE), ctl = otg->GOTGCTL;
    const HCD_HandleTypeDef *h = host.pData;
    snprintf(out, size, "%s5 V commandé %s, présent %s ; appareil %s, fils %lu%s ; étape %d/%d (HPRT %08lx, OTG %08lx)",
             !h || h->State == HAL_HCD_STATE_ERROR ? "contrôleur en erreur ; " : "", hprt & USB_OTG_HPRT_PPWR ? "oui" : "non",
             ctl & USB_OTG_GOTGCTL_ASVLD ? "oui" : "non", hprt & USB_OTG_HPRT_PCSTS ? "vu" : "non vu",
             (unsigned long)((hprt & USB_OTG_HPRT_PLSTS) >> USB_OTG_HPRT_PLSTS_Pos), hprt & USB_OTG_HPRT_POCA ? ", surintensité" : "",
             (int)host.gState, (int)host.EnumState, (unsigned long)hprt, (unsigned long)ctl);
}

bool usb_host_attached(void)
{
    return powered && host.device.is_connected != 0U;
}

bool c100_present(void)
{
    return active && host.gState == HOST_CLASS;
}

const char *c100_product(void)
{
    return product;
}

/* La tâche qui attend un URB est réveillée par l'interruption USB : pas d'attente active, la
 * tâche radio (prioritaire sur l'interface) ne lui vole plus de temps. */
static TaskHandle_t waiter;

void c100_urb_changed(uint8_t ch)
{
    (void)ch;
    if (waiter) {
        BaseType_t woken = pdFALSE;
        vTaskNotifyGiveFromISR(waiter, &woken);
        portYIELD_FROM_ISR(woken);
    }
}

/* Attend la fin d'un URB ; retourne l'état final ou USBH_URB_IDLE si délai dépassé.
 * En réception, NOTREADY n'est pas définitif : le HAL relance lui-même le canal après une
 * erreur de transaction (et le dongle répond parfois avec retard). */
static USBH_URBStateTypeDef wait_urb(uint8_t pipe, bool in, uint32_t timeout_ms)
{
    TickType_t t0 = xTaskGetTickCount();
    for (;;) {
        USBH_URBStateTypeDef st = USBH_LL_GetURBState(&host, pipe);
        if (st != USBH_URB_IDLE && !(in && st == USBH_URB_NOTREADY))
            return st;
        if (!active || xTaskGetTickCount() - t0 > pdMS_TO_TICKS(timeout_ms))
            return USBH_URB_IDLE;
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5));
    }
}

int c100_xfer(const uint8_t *cmd, uint16_t cmd_len, uint8_t *reply, uint16_t reply_max, uint32_t timeout_ms)
{
    if (!c100_present())
        return -1;

    static uint8_t out_buf[64];
    memcpy(out_buf, cmd, cmd_len);
    waiter = xTaskGetCurrentTaskHandle();
    ulTaskNotifyTake(pdTRUE, 0);
    TickType_t t0 = xTaskGetTickCount();
    for (;;) {
        USBH_BulkSendData(&host, out_buf, cmd_len, c100.out_pipe, 0);
        USBH_URBStateTypeDef st = wait_urb(c100.out_pipe, false, 1000);
        if (st == USBH_URB_DONE)
            break;
        if (st == USBH_URB_NOTREADY && xTaskGetTickCount() - t0 < pdMS_TO_TICKS(1000)) {
            vTaskDelay(1);
            continue;
        }
        HAL_HCD_HC_Halt(host.pData, c100.out_pipe);
        LOGW("usb", "envoi 0x%02x échoué (%d)", cmd[0], st);
        return -1;
    }

    uint16_t len = (uint16_t)((reply_max + c100.in_mps - 1) / c100.in_mps * c100.in_mps);
    USBH_BulkReceiveData(&host, reply, len, c100.in_pipe);
    USBH_URBStateTypeDef st = wait_urb(c100.in_pipe, true, timeout_ms);
    if (st != USBH_URB_DONE) {
        HAL_HCD_HC_Halt(host.pData, c100.in_pipe);
        if (st == USBH_URB_IDLE)
            LOGW("usb", "pas de réponse à 0x%02x", cmd[0]);
        else
            LOGW("usb", "réception 0x%02x échouée (%d)", cmd[0], st);
        return -1;
    }
    return (int)USBH_LL_GetLastXferSize(&host, c100.in_pipe);
}
