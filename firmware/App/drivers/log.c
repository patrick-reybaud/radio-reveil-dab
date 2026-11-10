#include "log.h"

#include <stdarg.h>
#include <stdbool.h>
#include <string.h>

#include "FreeRTOS.h"
#include "semphr.h"
#include "stm32h7xx_hal.h"
#include "task.h"

static UART_HandleTypeDef huart;
static SemaphoreHandle_t lock;

void log_init(void)
{
    GPIO_InitTypeDef gpio = {0};
    RCC_PeriphCLKInitTypeDef clk = {0};

    clk.PeriphClockSelection = RCC_PERIPHCLK_USART1;
    clk.Usart16ClockSelection = RCC_USART16CLKSOURCE_D2PCLK2;
    HAL_RCCEx_PeriphCLKConfig(&clk);

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_USART1_CLK_ENABLE();
    gpio.Pin = GPIO_PIN_9 | GPIO_PIN_10;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_PULLUP;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    gpio.Alternate = GPIO_AF7_USART1;
    HAL_GPIO_Init(GPIOA, &gpio);

    huart.Instance = USART1;
    huart.Init.BaudRate = 115200;
    huart.Init.WordLength = UART_WORDLENGTH_8B;
    huart.Init.StopBits = UART_STOPBITS_1;
    huart.Init.Parity = UART_PARITY_NONE;
    huart.Init.Mode = UART_MODE_TX_RX;
    huart.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    huart.Init.OverSampling = UART_OVERSAMPLING_16;
    HAL_UART_Init(&huart);
    HAL_UARTEx_EnableFifoMode(&huart);
    __HAL_UART_ENABLE_IT(&huart, UART_IT_RXNE);
    HAL_NVIC_SetPriority(USART1_IRQn, 10, 0);
    HAL_NVIC_EnableIRQ(USART1_IRQn);

    lock = xSemaphoreCreateMutex();
}

static void out(const char *s, size_t n)
{
    HAL_UART_Transmit(&huart, (const uint8_t *)s, n, 100);
}

static bool in_task(void)
{
    return xTaskGetSchedulerState() == taskSCHEDULER_RUNNING && !(SCB->ICSR & SCB_ICSR_VECTACTIVE_Msk);
}

void log_printf(const char *tag, const char *fmt, ...)
{
    char buf[256];
    int n = snprintf(buf, sizeof buf, "%7lu %-6s ", (unsigned long)HAL_GetTick(), tag);
    va_list ap;
    va_start(ap, fmt);
    n += vsnprintf(buf + n, sizeof buf - n, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof buf - 3)
        n = sizeof buf - 3;
    buf[n++] = '\r';
    buf[n++] = '\n';

    bool locked = in_task() && lock;
    if (locked)
        xSemaphoreTake(lock, portMAX_DELAY);
    out(buf, n);
    if (locked)
        xSemaphoreGive(lock);
}

/* printf de newlib */
int _write(int fd, const char *ptr, int len)
{
    (void)fd;
    bool locked = in_task() && lock;
    if (locked)
        xSemaphoreTake(lock, portMAX_DELAY);
    for (int i = 0; i < len; i++) {
        if (ptr[i] == '\n')
            out("\r", 1);
        out(&ptr[i], 1);
    }
    if (locked)
        xSemaphoreGive(lock);
    return len;
}

/* Réception par interruption dans un petit tampon circulaire */
static volatile uint8_t rx_buf[128];
static volatile uint8_t rx_head, rx_tail;

void USART1_IRQHandler(void)
{
    USART_TypeDef *u = huart.Instance;
    while (u->ISR & USART_ISR_RXNE_RXFNE) {
        uint8_t c = (uint8_t)u->RDR;
        uint8_t next = (uint8_t)((rx_head + 1) % sizeof rx_buf);
        if (next != rx_tail) {
            rx_buf[rx_head] = c;
            rx_head = next;
        }
    }
    u->ICR = USART_ICR_ORECF | USART_ICR_FECF | USART_ICR_NECF | USART_ICR_PECF;
}

int log_getc(void)
{
    if (rx_tail == rx_head)
        return -1;
    int c = rx_buf[rx_tail];
    rx_tail = (uint8_t)((rx_tail + 1) % sizeof rx_buf);
    return c;
}
