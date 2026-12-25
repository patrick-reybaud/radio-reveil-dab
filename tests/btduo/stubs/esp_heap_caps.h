#pragma once
#include <stddef.h>
#define MALLOC_CAP_DEFAULT 0
static inline size_t heap_caps_get_free_size(int caps) { (void)caps; return 123456; }
