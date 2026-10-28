/* Mini-cadre de test. */
#ifndef TEST_H
#define TEST_H

#include <stdio.h>

static int test_failures;

#define CHECK(cond) do { if (!(cond)) { \
    fprintf(stderr, "%s:%d: échec : %s\n", __FILE__, __LINE__, #cond); \
    if (++test_failures > 20) return 1; } } while (0)

#define CHECK_EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); if (_a != _b) { \
    fprintf(stderr, "%s:%d: échec : %s = %lld, attendu %lld\n", __FILE__, __LINE__, #a, _a, _b); \
    if (++test_failures > 20) return 1; } } while (0)

#define CHECK_STR(a, b) do { const char *_a = (a), *_b = (b); if (strcmp(_a, _b) != 0) { \
    fprintf(stderr, "%s:%d: échec : %s = \"%s\", attendu \"%s\"\n", __FILE__, __LINE__, #a, _a, _b); \
    if (++test_failures > 20) return 1; } } while (0)

#endif
