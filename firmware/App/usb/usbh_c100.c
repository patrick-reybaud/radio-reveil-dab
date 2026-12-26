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

void usb_host_init(void)
{
    USBH_Init(&host, user_cb, 0);
    USBH_RegisterClass(&host, &c100_class);
    USBH_Start(&host);
    powered = true;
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
    } else {
        active = false;
        USBH_Stop(&host);
        USB_DriveVbus(USB1_OTG_HS, 0);
    }
}

void usb_host_shutdown(void)
{
    active = false;
    powered = false;
    USBH_Stop(&host);                   /* 5 V coupé, cœur arrêté */
    USB_DriveVbus(USB1_OTG_HS, 0);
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
