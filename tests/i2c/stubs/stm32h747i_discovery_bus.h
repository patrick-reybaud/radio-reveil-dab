#pragma once
#include "registres.h"
extern I2C_HandleTypeDef hbus_i2c4;
#define BUS_I2C4_SCL_PIN 0x1000U
#define BUS_I2C4_SDA_PIN 0x2000U
#define BUS_I2C4_SCL_GPIO_PORT GPIOD
#define BUS_I2C4_SDA_GPIO_PORT GPIOD
