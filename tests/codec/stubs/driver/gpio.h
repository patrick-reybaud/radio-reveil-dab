/* Ce que board.c utilise du pilote GPIO d'ESP-IDF, relié au bus simulé de test_codec.c */
#pragma once
#include <stdint.h>
#define ESP_OK 0
#define BIT64(n) (1ULL << (n))
typedef int esp_err_t;
typedef enum { GPIO_MODE_INPUT = 1, GPIO_MODE_INPUT_OUTPUT_OD = 7 } gpio_mode_t;
typedef enum { GPIO_PULLUP_DISABLE, GPIO_PULLUP_ENABLE } gpio_pullup_t;
typedef struct {
    uint64_t pin_bit_mask;
    gpio_mode_t mode;
    gpio_pullup_t pull_up_en;
    int pull_down_en, intr_type;
} gpio_config_t;
esp_err_t gpio_config(const gpio_config_t *c);
esp_err_t gpio_set_level(int pin, uint32_t level);
int gpio_get_level(int pin);
esp_err_t gpio_set_direction(int pin, gpio_mode_t mode);
