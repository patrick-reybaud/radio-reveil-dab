#pragma once
#include <stdio.h>
extern int banc_traces;
#define LOG(tag, ...) do { if (banc_traces) { printf("    [" tag "] "); printf(__VA_ARGS__); putchar('\n'); } } while (0)
