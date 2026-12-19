#pragma once
#include <stdio.h>

#include "sim.h"
#define LOG(tag, ...) do { if (sim_verbose) { printf("[" tag "] "); printf(__VA_ARGS__); putchar('\n'); } } while (0)
