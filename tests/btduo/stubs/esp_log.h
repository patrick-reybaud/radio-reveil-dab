#pragma once
void banc_log(char level, const char *tag, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
#define ESP_LOGE(tag, ...) banc_log('E', tag, __VA_ARGS__)
#define ESP_LOGW(tag, ...) banc_log('W', tag, __VA_ARGS__)
#define ESP_LOGI(tag, ...) banc_log('I', tag, __VA_ARGS__)
#define ESP_LOGD(tag, ...) banc_log('D', tag, __VA_ARGS__)
/* horloge des traces (traces.h : TRACE_SERIE) */
static inline unsigned long esp_log_timestamp(void) { return 0; }
