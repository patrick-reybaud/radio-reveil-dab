/* Horloge simulée : heure du Mac, plus un décalage après un réglage manuel. */
#include <time.h>

#include "clock.h"

static int64_t offset;
static int64_t last_dab;

int64_t clock_utc(void)
{
    return (int64_t)time(NULL) + offset;
}

void clock_set_utc(int64_t utc, uint16_t ms, bool from_dab)
{
    (void)ms;
    offset = utc - (int64_t)time(NULL);
    if (from_dab)
        last_dab = utc;
}

bool clock_is_set(void)
{
    return true;
}

int64_t clock_last_dab_sync(void)
{
    return last_dab;
}
