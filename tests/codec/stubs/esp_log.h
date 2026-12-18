#pragma once
#include <stdio.h>
extern int verbose;
#define ESP_LOGI(tag, fmt, ...) do { if (verbose) printf("  I %s : " fmt "\n", tag, ##__VA_ARGS__); } while (0)
#define ESP_LOGW(tag, fmt, ...) do { if (verbose) printf("  W %s : " fmt "\n", tag, ##__VA_ARGS__); } while (0)
