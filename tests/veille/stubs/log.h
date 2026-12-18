#pragma once
#include <stdio.h>
extern int verbose;
#define LOG(tag, ...) do { if (verbose) { printf("   [%s] ", tag); printf(__VA_ARGS__); printf("\n"); } } while (0)
