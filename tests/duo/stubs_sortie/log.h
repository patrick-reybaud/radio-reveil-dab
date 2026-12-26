#pragma once
#define LOG(tag, ...) ((void)0)
enum { LOG_ERROR = 0, LOG_WARN = 1, LOG_INFO = 2, LOG_DEBUG = 3 };
#define log_write(level, ...) ((void)(level))
