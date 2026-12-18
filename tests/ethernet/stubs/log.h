#pragma once
#include <stdio.h>
extern int verbose;
#define LOG(tag, fmt, ...) do { if (verbose) printf("  %s : " fmt "\n", tag, ##__VA_ARGS__); } while (0)
