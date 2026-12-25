#include "btaudio.h"

#include <string.h>

#include "FreeRTOS.h"
#include "audio_out.h"
#include "log.h"
#include "resample.h"
#include "stm32h7xx_hal.h"
#include "task.h"

#define RING_FRAMES 24000u   /* 0,5 s à 48 kHz */
#define PREBUF 9600u         /* 200 ms d'avance avant de commencer à jouer */
#define OUT_AHEAD 4800u      /* 100 ms dans la sortie audio, le reste attend ici */
#define LATENCY 12000u       /* retard total visé : 250 ms, absorbe les rafales du Bluetooth */
#define SILENCE_MS 1000u     /* sans son pendant ce temps, la radio reprend */
#define CHUNK 240u

static int16_t ring[RING_FRAMES * 2] __attribute__((section(".sdram"), aligned(32)));
static volatile uint32_t ring_rd, ring_wr;   /* en trames, modulo 2^32 ; un écrivain, un lecteur */
static rs441_t rs;
static int16_t conv[RS441_MAX_OUT(CHUNK) * 2];

static volatile TickType_t last_feed;
static volatile uint32_t cur_rate, in_frames, dropped, underruns;
static volatile uint32_t min_level = 0xFFFFFFFFu, max_gap, peer_max;
static volatile bool feeding;   /* un flux arrive */
static volatile bool phone_paused;
static bool on, rebuffer;
static TickType_t last_reg;

static uint32_t level(void)
{
    return ring_wr - ring_rd;
}

void btaudio_init(void)
{
    rs441_init(&rs);
}

static void ring_write(const int16_t *pcm, uint32_t n)
{
    uint32_t space = RING_FRAMES - level();
    if (n > space) {
        dropped += n - space;
        n = space;
    }
    uint32_t wr = ring_wr;
    for (uint32_t i = 0; i < n; i++, wr++) {
        int16_t *d = &ring[(wr % RING_FRAMES) * 2];
        d[0] = pcm[2 * i];
        d[1] = pcm[2 * i + 1];
    }
    __DMB();
    ring_wr = wr;
}

void btaudio_phone_paused(bool paused)
{
    phone_paused = paused;
}

void btaudio_feed(const int16_t *pcm, uint32_t frames, uint32_t rate)
{
    if (phone_paused)
        return;
    if (rate != cur_rate) {
        cur_rate = rate;
        rs441_init(&rs);
        LOG("btaudio", "flux à %lu Hz", (unsigned long)rate);
    }
    in_frames += frames;
    TickType_t now = xTaskGetTickCount();
    if (feeding) {
        uint32_t gap = (now - last_feed) * portTICK_PERIOD_MS;
        if (gap > max_gap)
            max_gap = gap;
    } else {
        min_level = 0xFFFFFFFFu;   /* nouveau flux : statistiques remises à zéro */
        max_gap = 0;
        peer_max = 0;
    }
    last_feed = now;
    feeding = true;
    if (rate == 48000) {
        ring_write(pcm, frames);
        return;
    }
    while (frames) {
        uint32_t n = frames < CHUNK ? frames : CHUNK;
        ring_write(conv, rs441_process(&rs, pcm, n, conv));
        pcm += 2 * n;
        frames -= n;
    }
}

void btaudio_peer_fill(uint32_t frames)
{
    if (frames > peer_max)
        peer_max = frames;
}

bool btaudio_active(void)
{
    if (feeding && xTaskGetTickCount() - last_feed > pdMS_TO_TICKS(SILENCE_MS))
        feeding = false;
    if (!on) {
        if (feeding && level() >= PREBUF) {
            on = true;
            rebuffer = false;
            last_reg = xTaskGetTickCount();
        }
    } else if (!feeding) {
        on = false;
        ring_rd = ring_wr;   /* le reste du tampon ne sera plus joué */
    }
    return on;
}

void btaudio_pump(void)
{
    static int16_t chunk[CHUNK * 2];
    if (rebuffer) {
        if (level() < PREBUF)
            return;
        rebuffer = false;
    }
    while (audio_out_level() < OUT_AHEAD && level() >= CHUNK && audio_out_free() >= CHUNK) {
        uint32_t rd = ring_rd;
        for (uint32_t i = 0; i < CHUNK; i++, rd++) {
            const int16_t *s = &ring[(rd % RING_FRAMES) * 2];
            chunk[2 * i] = s[0];
            chunk[2 * i + 1] = s[1];
        }
        ring_rd = rd;
        audio_out_write(chunk, CHUNK);
    }
    uint32_t total = audio_out_level() + level();
    if (total < min_level)
        min_level = total;
    if (level() < CHUNK && audio_out_level() == 0) {
        /* Plus rien à jouer. Si le son arrive encore, c'est une coupure : on refait de l'avance.
         * Sinon c'est la fin du flux (pause sur le téléphone), qui n'est pas comptée. */
        uint32_t since = (xTaskGetTickCount() - last_feed) * portTICK_PERIOD_MS;
        if (since < 200) {
            underruns++;
            LOGW("btaudio", "coupure : dernier son reçu il y a %lu ms, plus long intervalle %lu ms, modem %lu trames",
                (unsigned long)since, (unsigned long)max_gap, (unsigned long)peer_max);
        }
        rebuffer = true;
        audio_out_regulate(0, 0);
        return;
    }
    TickType_t now = xTaskGetTickCount();
    if (now - last_reg >= pdMS_TO_TICKS(100)) {
        last_reg = now;
        audio_out_regulate(audio_out_level() + level(), LATENCY);
    }
}

void btaudio_stats(btaudio_stats_t *st)
{
    st->active = on;
    st->rate = cur_rate;
    st->in_frames = in_frames;
    st->level = level();
    st->dropped = dropped;
    st->underruns = underruns;
    st->min_level = min_level == 0xFFFFFFFFu ? 0 : min_level;
    st->max_gap_ms = max_gap;
    st->peer_max = peer_max;
}
