#pragma once
#include <stdio.h>
#define LOG(tag, ...) (printf("   [%s] ", tag), printf(__VA_ARGS__), printf("\n"))
