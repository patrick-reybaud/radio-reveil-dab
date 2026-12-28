#include "audio.h"

#include <assert.h>
#include <string.h>

#include "btlink_proto.h"
#include "esp_heap_caps.h"

struct audio_ring {
    uint8_t *buf;
    uint32_t frames;              /* puissance de 2 */
    volatile uint32_t rd, wr;     /* en trames, modulo 2^32 */
    volatile uint32_t in_frames, dropped;
};

/* Le téléphone envoie par rafales, et la liaison vide ce tampon en continu, 80 000 trames par seconde au
 * plus. 186 ms suffisaient tant qu'il jouait seul ; avec une enceinte ou le Wi-Fi, la radio du module le fait
 * attendre, et il envoie ensuite d'un coup tout ce qu'il a retenu : 371 ms (64 Ko de mémoire externe). */
static struct audio_ring phone_ring = {.frames = 16384u};
static struct audio_ring spk_ring = {.frames = BL_SPK_RING_FRAMES};
audio_ring_t *const audio_phone = &phone_ring;
audio_ring_t *const audio_spk = &spk_ring;

static volatile uint32_t rate = 44100;

_Static_assert((BL_SPK_RING_FRAMES & (BL_SPK_RING_FRAMES - 1)) == 0, "taille en puissance de 2");

void audio_init(void)
{
    /* En mémoire externe s'il y en a : 64 Ko de mémoire interne libérés, dont le Wi-Fi a besoin
     * quand il tourne avec le Bluetooth (replay) */
    /* (sans mémoire externe, le tampon du téléphone garde sa taille d'avant, 32 Ko de mémoire interne : le
     * modem doit démarrer quand même) */
    phone_ring.buf = heap_caps_malloc(phone_ring.frames * 4u, MALLOC_CAP_SPIRAM);
    if (!phone_ring.buf) {
        phone_ring.frames = 8192u;
        phone_ring.buf = heap_caps_malloc_prefer(phone_ring.frames * 4u, 2, MALLOC_CAP_SPIRAM, MALLOC_CAP_DEFAULT);
    }
    spk_ring.buf = heap_caps_malloc_prefer(spk_ring.frames * 4u, 2, MALLOC_CAP_SPIRAM, MALLOC_CAP_DEFAULT);
    assert(phone_ring.buf && spk_ring.buf);
}

void audio_set_rate(uint32_t hz)
{
    rate = hz;
}

uint32_t audio_rate(void)
{
    return rate;
}

uint8_t audio_rate_code(void)
{
    return rate == 48000 ? BL_RATE_48000 : BL_RATE_44100;
}

uint32_t audio_level(const audio_ring_t *r)
{
    return r->wr - r->rd;
}

uint32_t audio_room(const audio_ring_t *r)
{
    return r->frames - (r->wr - r->rd);
}

void audio_write(audio_ring_t *r, const uint8_t *pcm, uint32_t bytes)
{
    uint32_t n = bytes / 4u, space = r->frames - (r->wr - r->rd);
    r->in_frames += n;
    if (n > space) {
        r->dropped += n - space;
        n = space;
    }
    uint32_t pos = r->wr & (r->frames - 1u), first = r->frames - pos;
    if (first > n)
        first = n;
    memcpy(r->buf + pos * 4u, pcm, first * 4u);
    memcpy(r->buf, pcm + first * 4u, (n - first) * 4u);
    /* les données d'abord, l'index ensuite : le lecteur tourne sur l'autre cœur */
    __atomic_thread_fence(__ATOMIC_RELEASE);
    r->wr += n;
}

uint32_t audio_read(audio_ring_t *r, uint8_t *dst, uint32_t max_frames)
{
    uint32_t n = r->wr - r->rd;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (n > max_frames)
        n = max_frames;
    uint32_t pos = r->rd & (r->frames - 1u), first = r->frames - pos;
    if (first > n)
        first = n;
    memcpy(dst, r->buf + pos * 4u, first * 4u);
    memcpy(dst + first * 4u, r->buf, (n - first) * 4u);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    r->rd += n;
    return n;
}

void audio_flush(audio_ring_t *r)
{
    r->rd = r->wr;
}

void audio_stats(const audio_ring_t *r, audio_stats_t *st)
{
    st->in_frames = r->in_frames;
    st->dropped = r->dropped;
    st->level = r->wr - r->rd;
}
