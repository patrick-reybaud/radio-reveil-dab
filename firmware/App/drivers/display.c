/* Écran DSI en mode commande adapté : le LTDC lit le framebuffer (SDRAM) uniquement quand on
 * demande un rafraîchissement, et la dalle garde l'image dans sa GRAM. Le processeur peut donc
 * dormir avec l'heure affichée (veille).
 *
 * LVGL dessine par bandes dans deux tampons en SRAM AXI ; le DMA2D les recopie dans le
 * framebuffer. Au dernier morceau d'une trame, on lance un rafraîchissement DSI ; la copie
 * suivante attend la fin de ce rafraîchissement pour éviter les déchirures.
 */
#include "display.h"

#include <string.h>

#include "FreeRTOS.h"
#include "cpuclk.h"
#include "i2c_bus.h"
#include "log.h"
#include "lvgl.h"
#include "nt35510.h"
#include "otm8009a.h"
#include "power.h"
#include "semphr.h"
#include "stm32h747i_discovery.h"
#include "stm32h747i_discovery_bus.h"
#include "stm32h747i_discovery_ts.h"
#include "stm32h7xx_hal.h"

/* Paramètres LTDC du mode commande adapté (horizontalement 800 pixels actifs) */
#define HACT 800
#define VACT 480
#define HSYNC 1
#define HBP 1
#define HFP 1
#define VSYNC 1
#define VBP 1
#define VFP 1

#define DRAW_LINES 24

DSI_HandleTypeDef hlcd_dsi;
LTDC_HandleTypeDef hlcd_ltdc;
static DMA2D_HandleTypeDef hdma2d;

static uint16_t framebuffer[DISPLAY_W * DISPLAY_H] __attribute__((section(".sdram"), aligned(32)));
static uint8_t draw_buf1[DISPLAY_W * DRAW_LINES * 2] __attribute__((aligned(32)));
static uint8_t draw_buf2[DISPLAY_W * DRAW_LINES * 2] __attribute__((aligned(32)));

static SemaphoreHandle_t refresh_done;
static volatile bool refresh_busy;
static volatile uint32_t refresh_count;
static bool is_nt35510;
static uint8_t brightness = 100;

static int32_t dsi_io_write(uint16_t ch, uint16_t reg, uint8_t *data, uint16_t size)
{
    HAL_StatusTypeDef st;
    if (size <= 1)
        st = HAL_DSI_ShortWrite(&hlcd_dsi, ch, DSI_DCS_SHORT_PKT_WRITE_P1, reg, (uint32_t)data[size]);
    else
        st = HAL_DSI_LongWrite(&hlcd_dsi, ch, DSI_DCS_LONG_PKT_WRITE, size, (uint32_t)reg, data);
    return st == HAL_OK ? BSP_ERROR_NONE : BSP_ERROR_BUS_FAILURE;
}

static int32_t dsi_io_read(uint16_t ch, uint16_t reg, uint8_t *data, uint16_t size)
{
    return HAL_DSI_Read(&hlcd_dsi, ch, data, size, DSI_DCS_SHORT_PKT_READ, reg, data) == HAL_OK
               ? BSP_ERROR_NONE
               : BSP_ERROR_BUS_FAILURE;
}

/* Reset matériel de la dalle (XRES sur PG3) et rétroéclairage (PJ12) */
static void panel_reset(void)
{
    GPIO_InitTypeDef g = {0};
    __HAL_RCC_GPIOG_CLK_ENABLE();
    __HAL_RCC_GPIOJ_CLK_ENABLE();
    g.Pin = GPIO_PIN_3;
    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Pull = GPIO_PULLUP;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOG, &g);
    HAL_GPIO_WritePin(GPIOG, GPIO_PIN_3, GPIO_PIN_RESET);
    HAL_Delay(20);
    HAL_GPIO_WritePin(GPIOG, GPIO_PIN_3, GPIO_PIN_SET);
    HAL_Delay(10);

    g.Pin = GPIO_PIN_12;
    g.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOJ, &g);
    HAL_GPIO_WritePin(GPIOJ, GPIO_PIN_12, GPIO_PIN_SET);
}

static void dcs_short(uint8_t cmd, uint8_t param)
{
    HAL_DSI_ShortWrite(&hlcd_dsi, 0, param ? DSI_DCS_SHORT_PKT_WRITE_P1 : DSI_DCS_SHORT_PKT_WRITE_P0, cmd, param);
}

/* Horloge pixel LTDC : PLL3R = 5 MHz × 160 / 19 = 42 MHz */
static void ltdc_clock(void)
{
    RCC_PeriphCLKInitTypeDef clk = {0};
    clk.PeriphClockSelection = RCC_PERIPHCLK_LTDC;
    clk.PLL3.PLL3M = 5;
    clk.PLL3.PLL3N = 160;
    clk.PLL3.PLL3FRACN = 0;
    clk.PLL3.PLL3P = 2;
    clk.PLL3.PLL3Q = 2;
    clk.PLL3.PLL3R = 19;
    clk.PLL3.PLL3VCOSEL = RCC_PLL3VCOWIDE;
    clk.PLL3.PLL3RGE = RCC_PLL3VCIRANGE_2;
    HAL_RCCEx_PeriphCLKConfig(&clk);
}

static void ltdc_init(void)
{
    hlcd_ltdc.Instance = LTDC;
    HAL_LTDC_DeInit(&hlcd_ltdc);
    hlcd_ltdc.Init.HorizontalSync = HSYNC;
    hlcd_ltdc.Init.VerticalSync = VSYNC;
    hlcd_ltdc.Init.AccumulatedHBP = HSYNC + HBP;
    hlcd_ltdc.Init.AccumulatedVBP = VSYNC + VBP;
    hlcd_ltdc.Init.AccumulatedActiveH = VSYNC + VBP + VACT;
    hlcd_ltdc.Init.AccumulatedActiveW = HSYNC + HBP + HACT;
    hlcd_ltdc.Init.TotalHeigh = VSYNC + VBP + VACT + VFP;
    hlcd_ltdc.Init.TotalWidth = HSYNC + HBP + HACT + HFP;
    hlcd_ltdc.Init.Backcolor.Blue = 0;
    hlcd_ltdc.Init.Backcolor.Green = 0;
    hlcd_ltdc.Init.Backcolor.Red = 0;
    hlcd_ltdc.Init.HSPolarity = LTDC_HSPOLARITY_AL;
    hlcd_ltdc.Init.VSPolarity = LTDC_VSPOLARITY_AL;
    hlcd_ltdc.Init.DEPolarity = LTDC_DEPOLARITY_AL;
    hlcd_ltdc.Init.PCPolarity = LTDC_PCPOLARITY_IPC;
    HAL_LTDC_Init(&hlcd_ltdc);
}

static void ltdc_layer_init(void)
{
    LTDC_LayerCfgTypeDef l = {0};
    l.WindowX0 = 0;
    l.WindowX1 = DISPLAY_W;
    l.WindowY0 = 0;
    l.WindowY1 = DISPLAY_H;
    l.PixelFormat = LTDC_PIXEL_FORMAT_RGB565;
    l.FBStartAdress = (uint32_t)framebuffer;
    l.Alpha = 255;
    l.Alpha0 = 0;
    l.BlendingFactor1 = LTDC_BLENDING_FACTOR1_CA;
    l.BlendingFactor2 = LTDC_BLENDING_FACTOR2_CA;
    l.ImageWidth = DISPLAY_W;
    l.ImageHeight = DISPLAY_H;
    HAL_LTDC_ConfigLayer(&hlcd_ltdc, &l, 0);
}

static void msp_init(void)
{
    __HAL_RCC_LTDC_CLK_ENABLE();
    __HAL_RCC_LTDC_FORCE_RESET();
    __HAL_RCC_LTDC_RELEASE_RESET();
    __HAL_RCC_DMA2D_CLK_ENABLE();
    __HAL_RCC_DMA2D_FORCE_RESET();
    __HAL_RCC_DMA2D_RELEASE_RESET();
    __HAL_RCC_DSI_CLK_ENABLE();
    __HAL_RCC_DSI_FORCE_RESET();
    __HAL_RCC_DSI_RELEASE_RESET();

    HAL_NVIC_SetPriority(LTDC_IRQn, 9, 0);
    HAL_NVIC_EnableIRQ(LTDC_IRQn);
    HAL_NVIC_SetPriority(DSI_IRQn, 9, 0);
    HAL_NVIC_EnableIRQ(DSI_IRQn);
}

static void lp_commands(bool lp)
{
    DSI_LPCmdTypeDef c = {0};
    uint32_t on = lp ? 1 : 0;
    c.LPGenShortWriteNoP = on ? DSI_LP_GSW0P_ENABLE : DSI_LP_GSW0P_DISABLE;
    c.LPGenShortWriteOneP = on ? DSI_LP_GSW1P_ENABLE : DSI_LP_GSW1P_DISABLE;
    c.LPGenShortWriteTwoP = on ? DSI_LP_GSW2P_ENABLE : DSI_LP_GSW2P_DISABLE;
    c.LPGenShortReadNoP = on ? DSI_LP_GSR0P_ENABLE : DSI_LP_GSR0P_DISABLE;
    c.LPGenShortReadOneP = on ? DSI_LP_GSR1P_ENABLE : DSI_LP_GSR1P_DISABLE;
    c.LPGenShortReadTwoP = on ? DSI_LP_GSR2P_ENABLE : DSI_LP_GSR2P_DISABLE;
    c.LPGenLongWrite = on ? DSI_LP_GLW_ENABLE : DSI_LP_GLW_DISABLE;
    c.LPDcsShortWriteNoP = on ? DSI_LP_DSW0P_ENABLE : DSI_LP_DSW0P_DISABLE;
    c.LPDcsShortWriteOneP = on ? DSI_LP_DSW1P_ENABLE : DSI_LP_DSW1P_DISABLE;
    c.LPDcsShortReadNoP = on ? DSI_LP_DSR0P_ENABLE : DSI_LP_DSR0P_DISABLE;
    c.LPDcsLongWrite = on ? DSI_LP_DLW_ENABLE : DSI_LP_DLW_DISABLE;
    HAL_DSI_ConfigCommand(&hlcd_dsi, &c);
}

static bool panel_init(void)
{
    static NT35510_Object_t nt;
    static OTM8009A_Object_t otm;
    uint32_t id = 0;

    NT35510_IO_t nio = {.Address = 0, .GetTick = BSP_GetTick, .WriteReg = dsi_io_write, .ReadReg = dsi_io_read};
    NT35510_RegisterBusIO(&nt, &nio);
    if (NT35510_ReadID(&nt, &id) == NT35510_OK && id == NT35510_ID) {
        is_nt35510 = true;
        return NT35510_Init(&nt, NT35510_FORMAT_RGB888, NT35510_ORIENTATION_LANDSCAPE) == NT35510_OK;
    }
    OTM8009A_IO_t oio = {.Address = 0, .GetTick = BSP_GetTick, .WriteReg = dsi_io_write, .ReadReg = dsi_io_read};
    OTM8009A_RegisterBusIO(&otm, &oio);
    return OTM8009A_Init(&otm, OTM8009A_FORMAT_RGB888, OTM8009A_ORIENTATION_LANDSCAPE) == OTM8009A_OK;
}

bool display_init(void)
{
    refresh_done = xSemaphoreCreateBinary();
    memset(framebuffer, 0, sizeof framebuffer);

    panel_reset();
    msp_init();

    ltdc_clock();

    /* DSI : 2 voies à 500 Mbit/s */
    DSI_PLLInitTypeDef pll = {.PLLNDIV = 100, .PLLIDF = DSI_PLL_IN_DIV5, .PLLODF = DSI_PLL_OUT_DIV1};
    hlcd_dsi.Instance = DSI;
    HAL_DSI_DeInit(&hlcd_dsi);
    hlcd_dsi.Init.NumberOfLanes = DSI_TWO_DATA_LANES;
    hlcd_dsi.Init.TXEscapeCkdiv = 4;
    if (HAL_DSI_Init(&hlcd_dsi, &pll) != HAL_OK)
        return false;

    DSI_CmdCfgTypeDef cmd = {0};
    cmd.VirtualChannelID = 0;
    cmd.HSPolarity = DSI_HSYNC_ACTIVE_HIGH;
    cmd.VSPolarity = DSI_VSYNC_ACTIVE_HIGH;
    cmd.DEPolarity = DSI_DATA_ENABLE_ACTIVE_HIGH;
    cmd.ColorCoding = DSI_RGB888;
    cmd.CommandSize = HACT;
    cmd.TearingEffectSource = DSI_TE_DSILINK;
    cmd.TearingEffectPolarity = DSI_TE_RISING_EDGE;
    cmd.VSyncPol = DSI_VSYNC_FALLING;
    cmd.AutomaticRefresh = DSI_AR_DISABLE;
    cmd.TEAcknowledgeRequest = DSI_TE_ACKNOWLEDGE_ENABLE;
    HAL_DSI_ConfigAdaptedCommandMode(&hlcd_dsi, &cmd);
    lp_commands(true);

    ltdc_init();
    HAL_DSI_Start(&hlcd_dsi);

    DSI_PHY_TimerTypeDef phy = {0};
    phy.ClockLaneHS2LPTime = 35;
    phy.ClockLaneLP2HSTime = 35;
    phy.DataLaneHS2LPTime = 35;
    phy.DataLaneLP2HSTime = 35;
    phy.DataLaneMaxReadTime = 0;
    phy.StopWaitTime = 10;
    HAL_DSI_ConfigPhyTimer(&hlcd_dsi, &phy);

    HAL_DSI_ConfigFlowControl(&hlcd_dsi, DSI_FLOW_CONTROL_BTA);
    bool ok = panel_init();
    lp_commands(false);
    HAL_DSI_ForceRXLowPower(&hlcd_dsi, ENABLE);

    __HAL_DSI_WRAPPER_DISABLE(&hlcd_dsi);
    ltdc_layer_init();
    __HAL_DSI_WRAPPER_ENABLE(&hlcd_dsi);

    hdma2d.Instance = DMA2D;
    log_write(ok ? LOG_INFO : LOG_ERROR, "lcd", "dalle %s %s", display_panel_name(), ok ? "ok" : "ERREUR");
    return ok;
}

const char *display_panel_name(void)
{
    return is_nt35510 ? "NT35510" : "OTM8009A";
}

uint32_t display_refresh_count(void)
{
    return refresh_count;
}

void HAL_DSI_EndOfRefreshCallback(DSI_HandleTypeDef *hdsi)
{
    (void)hdsi;
    BaseType_t woken = pdFALSE;
    refresh_busy = false;
    refresh_count++;
    xSemaphoreGiveFromISR(refresh_done, &woken);
    portYIELD_FROM_ISR(woken);
}

void DSI_IRQHandler(void)
{
    HAL_DSI_IRQHandler(&hlcd_dsi);
}

void LTDC_IRQHandler(void)
{
    HAL_LTDC_IRQHandler(&hlcd_ltdc);
}

static void wait_refresh(void)
{
    while (refresh_busy) {
        if (xSemaphoreTake(refresh_done, pdMS_TO_TICKS(100)) != pdTRUE && refresh_busy) {
            LOG("lcd", "rafraîchissement DSI bloqué");
            refresh_busy = false;
        }
    }
}

static void start_refresh(void)
{
    xSemaphoreTake(refresh_done, 0);
    refresh_busy = true;
    if (HAL_DSI_Refresh(&hlcd_dsi) != HAL_OK)
        refresh_busy = false;
}

/* Copie d'une zone RGB565 vers le framebuffer par DMA2D */
static void copy_area(const lv_area_t *a, const uint8_t *px)
{
    uint32_t w = lv_area_get_width(a), h = lv_area_get_height(a);
    SCB_CleanDCache_by_Addr((uint32_t *)((uint32_t)px & ~31u), (int32_t)(w * h * 2 + 32));

    hdma2d.Init.Mode = DMA2D_M2M;
    hdma2d.Init.ColorMode = DMA2D_OUTPUT_RGB565;
    hdma2d.Init.OutputOffset = DISPLAY_W - w;
    hdma2d.Init.AlphaInverted = DMA2D_REGULAR_ALPHA;
    hdma2d.Init.RedBlueSwap = DMA2D_RB_REGULAR;
    hdma2d.LayerCfg[1].AlphaMode = DMA2D_NO_MODIF_ALPHA;
    hdma2d.LayerCfg[1].InputAlpha = 0xFF;
    hdma2d.LayerCfg[1].InputColorMode = DMA2D_INPUT_RGB565;
    hdma2d.LayerCfg[1].InputOffset = 0;
    hdma2d.LayerCfg[1].RedBlueSwap = DMA2D_RB_REGULAR;
    hdma2d.LayerCfg[1].AlphaInverted = DMA2D_REGULAR_ALPHA;
    HAL_DMA2D_Init(&hdma2d);
    HAL_DMA2D_ConfigLayer(&hdma2d, 1);
    uint32_t dst = (uint32_t)&framebuffer[a->y1 * DISPLAY_W + a->x1];
    HAL_DMA2D_Start(&hdma2d, (uint32_t)px, dst, w, h);
    HAL_DMA2D_PollForTransfer(&hdma2d, 50);
}

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px)
{
    wait_refresh();
    copy_area(area, px);
    if (lv_display_flush_is_last(disp) && brightness > 0)
        start_refresh();
    lv_display_flush_ready(disp);
}

/* Le toucher en cours a sorti le poste d'une veille écran éteint pour montrer l'heure : il n'est pas
 * transmis à l'interface, jusqu'à ce que le doigt se lève */
static bool touch_swallow;
/* Un toucher a été vu pendant que la dalle dormait (veille écran éteint, entre deux sommeils du
 * processeur) : power.c le lit pour montrer l'heure, si le réglage le demande */
static bool touch_asleep;

void display_touch_swallow(void)
{
    touch_swallow = true;
}

bool display_touch_asleep(void)
{
    bool seen = touch_asleep;
    touch_asleep = false;
    return seen;
}

static void touch_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    static int32_t last_x, last_y;
    TS_State_t st = {0};
    i2c_bus_lock();
    int32_t err = BSP_TS_GetState(0, &st);
    if (err != BSP_ERROR_NONE)
        i2c_bus_check();
    i2c_bus_unlock();
    /* Dalle endormie : l'interface ne doit rien recevoir, elle agirait à l'aveugle sur un écran
     * qu'on ne voit pas. Le toucher est seulement noté, et ignoré jusqu'à ce que le doigt se lève. */
    if (power_screen_asleep() && err == BSP_ERROR_NONE && st.TouchDetected)
        touch_asleep = touch_swallow = true;
    if (touch_swallow && err == BSP_ERROR_NONE && !st.TouchDetected)
        touch_swallow = false;
    if (err == BSP_ERROR_NONE && st.TouchDetected && !touch_swallow) {
        cpuclk_touch();
        last_x = st.TouchX;
        last_y = st.TouchY;
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
    data->point.x = last_x;
    data->point.y = last_y;
}

/* Temps de l'interface : le tick de FreeRTOS, figé en Stop, plus le temps dormi. Sans cela une
 * notification ou le retour d'un menu à l'horloge mettraient des minutes en veille. */
static uint32_t tick_cb(void)
{
    return xTaskGetTickCount() + power_slept_ms();
}

void display_lvgl_init(void)
{
    lv_tick_set_cb(tick_cb);
    lv_display_t *disp = lv_display_create(DISPLAY_W, DISPLAY_H);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(disp, draw_buf1, draw_buf2, sizeof draw_buf1, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush_cb);

    TS_Init_t ts = {0};
    ts.Width = DISPLAY_W;
    ts.Height = DISPLAY_H;
    ts.Orientation = TS_SWAP_XY | TS_SWAP_Y;
    ts.Accuracy = 0;
    if (BSP_TS_Init(0, &ts) != BSP_ERROR_NONE)
        LOGE("lcd", "tactile absent");
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, touch_read);
    /* 10 ms au lieu de 30 : un appui bref n'est plus manqué et la réaction est immédiate */
    lv_timer_set_period(lv_indev_get_read_timer(indev), 10);
}

void display_brightness(uint8_t percent)
{
    if (percent > 100)
        percent = 100;
    /* Plus bas, la dalle s'éteint d'elle-même : 0 reste la seule façon de l'éteindre */
    if (percent > 0 && percent < DISPLAY_BRIGHTNESS_MIN)
        percent = DISPLAY_BRIGHTNESS_MIN;
    wait_refresh();
    if (percent == 0 && brightness > 0) {
        dcs_short(0x28, 0); /* DISPOFF */
    } else if (percent > 0) {
        if (brightness == 0) {
            /* Ce que LVGL a dessiné écran éteint n'a pas été envoyé à la dalle (flush_cb), qui
             * garde sa dernière image : on lui envoie l'image à jour avant de la rallumer, sinon
             * elle montrerait l'ancienne jusqu'au prochain changement à l'écran. */
            start_refresh();
            wait_refresh();
            dcs_short(0x29, 0); /* DISPON */
        }
        dcs_short(0x51, (uint8_t)(percent * 255 / 100)); /* WRDISBV */
    }
    brightness = percent;
}

static bool ulpm;
bool display_use_ulpm = false;

void display_suspend(void)
{
    wait_refresh();
    if (display_use_ulpm)
        ulpm = HAL_DSI_EnterULPM(&hlcd_dsi) == HAL_OK;
}

void display_resume(void)
{
    ltdc_clock();
    if (ulpm && HAL_DSI_ExitULPM(&hlcd_dsi) != HAL_OK)
        LOGE("lcd", "sortie d'ULPM impossible");
    ulpm = false;
}

void display_off(void)
{
    wait_refresh();
    dcs_short(0x28, 0); /* DISPOFF */
    HAL_Delay(20);
    dcs_short(0x10, 0); /* SLPIN */
    HAL_Delay(120);
    HAL_GPIO_WritePin(GPIOJ, GPIO_PIN_12, GPIO_PIN_RESET);
    brightness = 0;
}

/* Réveil de la dalle après display_off : sortie de sommeil, rétroéclairage rallumé. L'image
 * reste éteinte (DISPOFF) jusqu'au prochain display_brightness(> 0). */
void display_on(void)
{
    HAL_GPIO_WritePin(GPIOJ, GPIO_PIN_12, GPIO_PIN_SET);
    dcs_short(0x11, 0); /* SLPOUT */
    HAL_Delay(120);
    brightness = 0;
}
