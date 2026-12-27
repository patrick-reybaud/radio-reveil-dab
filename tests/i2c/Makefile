# Bus I2C du tactile et du codec : le vrai pilote de ST et le vrai i2c_bus.c, face à un périphérique simulé.
#   make -C tests/i2c
ROOT := ../..
B := build
HAL := $(ROOT)/firmware/Drivers/STM32H7xx_HAL_Driver
PUCE := $(ROOT)/firmware/Drivers/CMSIS/Device/ST/STM32H7xx/Include/stm32h747xx.h

all: $(B)/banc
	$(B)/banc

$(B)/banc: banc.cpp extrait.py $(ROOT)/firmware/App/drivers/i2c_bus.c $(ROOT)/firmware/App/drivers/i2c_bus.h $(ROOT)/firmware/App/drivers/touch.c $(wildcard stubs/*.h) | $(B)
	python3 extrait.py $(HAL)/Src/stm32h7xx_hal_i2c.c $(PUCE) $(HAL)/Inc/stm32h7xx_hal_i2c.h $(B)
	$(CXX) -std=c++17 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wextra -Wno-unused-parameter -Wno-constant-conversion -Wno-missing-field-initializers \
	  -Istubs -I$(B) -I$(ROOT)/firmware/App/drivers -I$(ROOT)/firmware/CM7/Core/Inc \
	  -I$(ROOT)/firmware/Drivers/BSP/Components/ft6x06 banc.cpp -o $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
