#pragma once
#include <stdbool.h>
static inline void i2c_bus_lock(void) {}
static inline void i2c_bus_unlock(void) {}
static inline bool i2c_bus_repair(void) { return false; }
