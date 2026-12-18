#pragma once
enum { LED1, LED3 };
static inline void BSP_LED_Init(int l) { (void)l; }
void BSP_LED_Toggle(int l);
