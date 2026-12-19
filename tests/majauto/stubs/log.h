#pragma once
#include <stdio.h>
extern int verbose;
#define LOG(tag, ...) do { if (verbose) { printf("      [" tag "] "); printf(__VA_ARGS__); putchar('\n'); } } while (0)
