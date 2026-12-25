#pragma once
#include <stdio.h>
#include "FreeRTOS.h"
extern int verbose;
#define LOG(tag, ...) do { if (verbose) { printf("   %7u [%s] ", xTaskGetTickCount(), tag); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* niveaux (drivers/log.h) : dans ce banc, tout s'écrit de la même façon */
#define LOGW LOG
#define LOGE LOG
#define LOGD LOG
enum { LOG_ERROR = 0, LOG_WARN = 1, LOG_INFO = 2, LOG_DEBUG = 3 };
#define log_write(level, ...) do { (void)(level); LOG(__VA_ARGS__); } while (0)
