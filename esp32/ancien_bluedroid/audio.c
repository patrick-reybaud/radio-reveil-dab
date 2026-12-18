#include "audio.h"

#include <assert.h>
#include <string.h>

#include "btlink_proto.h"
#include "esp_heap_caps.h"

#define RING_FRAMES 8192u   /* 186 ms à 44,1 kHz ; puissance de 2 */
#define MASK (RING_FRAMES - 1u)

static uint8_t *ring;                 /* 4 octets par trame */
static volatile uint32_t rd, wr;      /* en trames, modulo 2^32 */
static volatile uint32_t rate = 44100, in_frames, dropped;

void audio_init(void)
{
    ring = heap_caps_malloc(RING_FRAMES * 4u, MALLOC_CAP_DEFAULT);
    assert(ring);
}

void audio_set_rate(uint32_t hz)
{
    rate = hz;
}

uint8_t audio_rate_code(void)
{
    return rate == 48000 ? BL_RATE_48000 : BL_RATE_44100;
}

uint32_t audio_level(void)
{
    return wr - rd;
}

uint32_t audio_room(void)
{
    return RING_FRAMES - (wr - rd);
}

void audio_write(const uint8_t *pcm, uint32_t bytes)
{
    uint32_t n = bytes / 4u, space = RING_FRAMES - (wr - rd);
    in_frames += n;
    if (n > space) {
        dropped += n - space;
        n = space;
    }
    uint32_t pos = wr & MASK, first = RING_FRAMES - pos;
    if (first > n)
        first = n;
    memcpy(ring + pos * 4u, pcm, first * 4u);
    memcpy(ring, pcm + first * 4u, (n - first) * 4u);
    wr += n;
}

uint32_t audio_read(uint8_t *dst, uint32_t max_frames)
{
    uint32_t n = wr - rd;
    if (n > max_frames)
        n = max_frames;
    uint32_t pos = rd & MASK, first = RING_FRAMES - pos;
    if (first > n)
        first = n;
    memcpy(dst, ring + pos * 4u, first * 4u);
    memcpy(dst + first * 4u, ring, (n - first) * 4u);
    rd += n;
    return n;
}

void audio_stats(audio_stats_t *st)
{
    st->rate = rate;
    st->in_frames = in_frames;
    st->dropped = dropped;
    st->level = wr - rd;
}
