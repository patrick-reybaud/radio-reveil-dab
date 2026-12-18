#pragma once
#include <stdbool.h>
#include <stdint.h>
bool app_low_power_wanted(void);
void app_user_activity(void);
bool app_next_alarm(int64_t *utc, int *index);
void app_display_restored(void);
void app_peek(void);
void app_radio_on(void);
void app_deep_off(void);
