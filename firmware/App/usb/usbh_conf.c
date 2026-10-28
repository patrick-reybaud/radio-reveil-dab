/* Lien entre la pile ST USB Host et le pilote HCD : OTG HS en ULPI (USB3320).
 * La PHY commande l'interrupteur VBUS du connecteur (CPEN) ; USBH_LL_DriverVBUS coupe le 5 V
 * du dongle en veille. */
#include "FreeRTOS.h"
#include "stm32h7xx_hal.h"
#include "task.h"
#include "usbh_core.h"

HCD_HandleTypeDef hhcd;

static void gpio_af(GPIO_TypeDef *port, uint32_t pins)
{
    GPIO_InitTypeDef g = {0};
    g.Pin = pins;
    g.Mode = GPIO_MODE_AF_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    g.Alternate = GPIO_AF10_OTG1_HS;
    HAL_GPIO_Init(port, &g);
}

void HAL_HCD_MspInit(HCD_HandleTypeDef *h)
{
    if (h->Instance != USB1_OTG_HS)
        return;
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOH_CLK_ENABLE();
    __HAL_RCC_GPIOI_CLK_ENABLE();
    /* ULPI : CK PA5, D0 PA3, D1-D7 PB0 PB1 PB10 PB11 PB12 PB13 PB5, STP PC0, NXT PH4, DIR PI11 */
    gpio_af(GPIOA, GPIO_PIN_3 | GPIO_PIN_5);
    gpio_af(GPIOB, GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_5 | GPIO_PIN_10 | GPIO_PIN_11 | GPIO_PIN_12 | GPIO_PIN_13);
    gpio_af(GPIOC, GPIO_PIN_0);
    gpio_af(GPIOH, GPIO_PIN_4);
    gpio_af(GPIOI, GPIO_PIN_11);

    __HAL_RCC_USB1_OTG_HS_ULPI_CLK_ENABLE();
    __HAL_RCC_USB1_OTG_HS_CLK_ENABLE();
    HAL_NVIC_SetPriority(OTG_HS_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(OTG_HS_IRQn);
}

void HAL_HCD_MspDeInit(HCD_HandleTypeDef *h)
{
    if (h->Instance != USB1_OTG_HS)
        return;
    HAL_NVIC_DisableIRQ(OTG_HS_IRQn);
    __HAL_RCC_USB1_OTG_HS_CLK_DISABLE();
    __HAL_RCC_USB1_OTG_HS_ULPI_CLK_DISABLE();
}

void OTG_HS_IRQHandler(void)
{
    HAL_HCD_IRQHandler(&hhcd);
}

void HAL_HCD_SOF_Callback(HCD_HandleTypeDef *h) { USBH_LL_IncTimer(h->pData); }
void HAL_HCD_Connect_Callback(HCD_HandleTypeDef *h) { USBH_LL_Connect(h->pData); }
void HAL_HCD_Disconnect_Callback(HCD_HandleTypeDef *h) { USBH_LL_Disconnect(h->pData); }
void HAL_HCD_PortEnabled_Callback(HCD_HandleTypeDef *h) { USBH_LL_PortEnabled(h->pData); }
void HAL_HCD_PortDisabled_Callback(HCD_HandleTypeDef *h) { USBH_LL_PortDisabled(h->pData); }

void c100_urb_changed(uint8_t ch);

void HAL_HCD_HC_NotifyURBChange_Callback(HCD_HandleTypeDef *h, uint8_t ch, HCD_URBStateTypeDef st)
{
    (void)h;
    (void)st;
    c100_urb_changed(ch);
}

USBH_StatusTypeDef USBH_LL_Init(USBH_HandleTypeDef *phost)
{
    hhcd.Instance = USB1_OTG_HS;
    hhcd.Init.Host_channels = 11;
    hhcd.Init.dma_enable = 0;
    hhcd.Init.low_power_enable = 0;
    hhcd.Init.phy_itface = HCD_PHY_ULPI;
    hhcd.Init.Sof_enable = 0;
    hhcd.Init.speed = HCD_SPEED_HIGH;
    hhcd.Init.vbus_sensing_enable = 0;
    hhcd.Init.use_external_vbus = 1;
    hhcd.Init.lpm_enable = 0;
    hhcd.pData = phost;
    phost->pData = &hhcd;
    if (HAL_HCD_Init(&hhcd) != HAL_OK)
        return USBH_FAIL;
    USBH_LL_SetTimer(phost, HAL_HCD_GetCurrentFrame(&hhcd));
    return USBH_OK;
}

USBH_StatusTypeDef USBH_LL_DeInit(USBH_HandleTypeDef *phost)
{
    HAL_HCD_DeInit(phost->pData);
    return USBH_OK;
}

USBH_StatusTypeDef USBH_LL_Start(USBH_HandleTypeDef *phost)
{
    HAL_HCD_Start(phost->pData);
    return USBH_OK;
}

USBH_StatusTypeDef USBH_LL_Stop(USBH_HandleTypeDef *phost)
{
    HAL_HCD_Stop(phost->pData);
    return USBH_OK;
}

USBH_SpeedTypeDef USBH_LL_GetSpeed(USBH_HandleTypeDef *phost)
{
    switch (HAL_HCD_GetCurrentSpeed(phost->pData)) {
    case 0:
        return USBH_SPEED_HIGH;
    case 2:
        return USBH_SPEED_LOW;
    default:
        return USBH_SPEED_FULL;
    }
}

USBH_StatusTypeDef USBH_LL_ResetPort(USBH_HandleTypeDef *phost)
{
    HAL_HCD_ResetPort(phost->pData);
    return USBH_OK;
}

uint32_t USBH_LL_GetLastXferSize(USBH_HandleTypeDef *phost, uint8_t pipe)
{
    return HAL_HCD_HC_GetXferCount(phost->pData, pipe);
}

USBH_StatusTypeDef USBH_LL_OpenPipe(USBH_HandleTypeDef *phost, uint8_t pipe, uint8_t epnum, uint8_t dev_address,
                                    uint8_t speed, uint8_t ep_type, uint16_t mps)
{
    HAL_HCD_HC_Init(phost->pData, pipe, epnum, dev_address, speed, ep_type, mps);
    return USBH_OK;
}

USBH_StatusTypeDef USBH_LL_ClosePipe(USBH_HandleTypeDef *phost, uint8_t pipe)
{
    HAL_HCD_HC_Halt(phost->pData, pipe);
    return USBH_OK;
}

USBH_StatusTypeDef USBH_LL_SubmitURB(USBH_HandleTypeDef *phost, uint8_t pipe, uint8_t direction, uint8_t ep_type,
                                     uint8_t token, uint8_t *pbuff, uint16_t length, uint8_t do_ping)
{
    HAL_HCD_HC_SubmitRequest(phost->pData, pipe, direction, ep_type, token, pbuff, length, do_ping);
    return USBH_OK;
}

USBH_URBStateTypeDef USBH_LL_GetURBState(USBH_HandleTypeDef *phost, uint8_t pipe)
{
    return (USBH_URBStateTypeDef)HAL_HCD_HC_GetURBState(phost->pData, pipe);
}

/* La PHY ULPI pilote CPEN (alimentation du port) quand le cœur positionne PPWR */
USBH_StatusTypeDef USBH_LL_DriverVBUS(USBH_HandleTypeDef *phost, uint8_t state)
{
    USB_OTG_GlobalTypeDef *usb = ((HCD_HandleTypeDef *)phost->pData)->Instance;
    USB_DriveVbus(usb, state);
    USBH_Delay(200);
    return USBH_OK;
}

USBH_StatusTypeDef USBH_LL_SetToggle(USBH_HandleTypeDef *phost, uint8_t pipe, uint8_t toggle)
{
    (void)phost;
    if (hhcd.hc[pipe].ep_is_in)
        hhcd.hc[pipe].toggle_in = toggle;
    else
        hhcd.hc[pipe].toggle_out = toggle;
    return USBH_OK;
}

uint8_t USBH_LL_GetToggle(USBH_HandleTypeDef *phost, uint8_t pipe)
{
    (void)phost;
    return hhcd.hc[pipe].ep_is_in ? hhcd.hc[pipe].toggle_in : hhcd.hc[pipe].toggle_out;
}

void USBH_Delay(uint32_t ms)
{
    if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING)
        vTaskDelay(pdMS_TO_TICKS(ms) ? pdMS_TO_TICKS(ms) : 1);
    else
        HAL_Delay(ms);
}
