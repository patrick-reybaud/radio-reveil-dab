#include "btaudio.h"

#include <string.h>

#include "FreeRTOS.h"
#include "audio_out.h"
#include "log.h"
#include "resample.h"
#include "stm32h7xx_hal.h"
#include "task.h"

#define RING_FRAMES 65536u   /* 1,4 s à 48 kHz ; puissance de 2 : les index peuvent faire le tour */
#define OUT_AHEAD 4800u      /* 100 ms dans la sortie audio, le reste attend ici */
#define SILENCE_MS 1000u     /* sans son pendant ce temps, la radio reprend */
#define CHUNK 240u
/* Retard total visé : l'avance qui absorbe les rafales et les trous du Bluetooth. Un quart de seconde
 * suffit quand le téléphone est seul à occuper la radio du module ; avec une enceinte reliée en même
 * temps, ou le Wi-Fi allumé, les trous dépassent souvent cette durée (poste du 28/12/2026 : « énormes
 * coupures »). L'avance s'adapte donc : chaque coupure l'allonge de 100 ms, jusqu'à trois quarts de
 * seconde, et cinq minutes sans coupure la raccourcissent de 50 ms. Elle est gardée d'un morceau à
 * l'autre, jusqu'à la mise en veille : les conditions sont celles de la pièce, pas du morceau. */
#define LAT_MIN 12000u       /* 250 ms */
#define LAT_MAX 36000u       /* 750 ms */
#define LAT_STEP 4800u
#define LAT_BACK 2400u
#define LAT_CALM_MS 300000u
#define PREBUF_LESS 2400u    /* on commence à jouer 50 ms sous le retard visé */
/* Après un trou, le téléphone envoie d'un coup tout ce qu'il a gardé : le retard grandit d'autant, et
 * l'horloge du codec, qui ne se corrige que de 150 ppm, mettrait des minutes à le résorber. Un quart de
 * seconde de trop pendant deux secondes : le surplus est sauté. */
#define EXCESS 12000u
#define EXCESS_MS 2000u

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
static bool dry;                        /* le tampon s'est vidé pendant le flux : coupure, si le son revient */
static TickType_t dry_at;
static TickType_t cut_said;             /* dernière coupure écrite au journal */
static uint32_t cuts_unsaid;            /* et celles qui ne l'ont pas été depuis */
#define CUT_SAY_MS 10000u               /* une ligne par dix secondes au plus : des coupures en série ne le remplissent pas */
static TickType_t last_reg;
static uint32_t latency = LAT_MIN;      /* retard visé en ce moment */
static TickType_t calm_since;           /* dernière coupure, ou dernier raccourcissement */
static TickType_t excess_since;
static bool excess;
static volatile uint32_t trimmed;       /* trames sautées pour revenir au retard visé */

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
        if (feeding && level() >= latency - PREBUF_LESS) {
            on = true;
            rebuffer = dry = false;
            excess = false;
            last_reg = calm_since = xTaskGetTickCount();
        }
    } else if (!feeding) {
        on = false;
        dry = false;         /* c'était la fin du flux (pause sur le téléphone), pas une coupure */
        ring_rd = ring_wr;   /* le reste du tampon ne sera plus joué */
    }
    return on;
}

void btaudio_pump(void)
{
    static int16_t chunk[CHUNK * 2];
    if (rebuffer) {
        if (dry && level() >= CHUNK) {
            /* Le son est revenu avant que le flux soit tenu pour fini : c'était un trou, et il s'est
             * entendu. (Jusqu'à la radio 0.19, seuls comptaient les tampons vidés moins de 200 ms après le
             * dernier son reçu : un trou plus long que l'avance, le cas ordinaire, ne laissait aucune trace.)
             * L'avance est allongée avant de reprendre : c'est celle-là qu'on attend, dès cette coupure. */
            dry = false;
            underruns++;
            latency = latency + LAT_STEP > LAT_MAX ? LAT_MAX : latency + LAT_STEP;
            calm_since = xTaskGetTickCount();
            if (underruns <= 5 || calm_since - cut_said >= pdMS_TO_TICKS(CUT_SAY_MS)) {
                LOGW("btaudio", "coupure de %lu ms au moins : le son du téléphone a manqué (plus long intervalle %lu ms, modem "
                    "jusqu'à %lu trames) ; avance portée à %lu ms ; %lu autre(s) depuis la dernière ligne",
                    (unsigned long)((calm_since - dry_at) * portTICK_PERIOD_MS), (unsigned long)max_gap, (unsigned long)peer_max,
                    (unsigned long)(latency / 48u), (unsigned long)cuts_unsaid);
                cut_said = calm_since;
                cuts_unsaid = 0;
            } else {
                cuts_unsaid++;
            }
        }
        if (level() < latency - PREBUF_LESS)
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
        /* Plus rien à jouer : on refait de l'avance. Si le son revient, c'était une coupure, comptée à ce
         * moment-là ; s'il ne revient pas, la fin du flux (pause sur le téléphone). */
        dry = true;
        dry_at = xTaskGetTickCount();
        rebuffer = true;
        excess = false;
        audio_out_regulate(0, 0);
        return;
    }
    TickType_t now = xTaskGetTickCount();
    /* Longtemps sans coupure : un peu moins d'avance. L'horloge du codec la résorbe, sans rien sauter. */
    if (latency > LAT_MIN && now - calm_since >= pdMS_TO_TICKS(LAT_CALM_MS)) {
        latency -= LAT_BACK;
        calm_since = now;
        LOG("btaudio", "cinq minutes sans coupure : avance ramenée à %lu ms", (unsigned long)(latency / 48u));
    }
    /* Retard resté bien au-dessus de celui visé (rafale après un trou) : le surplus est sauté */
    if (total > latency + EXCESS) {
        if (!excess) {
            excess = true;
            excess_since = now;
        } else if (now - excess_since >= pdMS_TO_TICKS(EXCESS_MS)) {
            uint32_t drop = total - latency;
            if (drop > level())
                drop = level();
            ring_rd += drop;
            trimmed += drop;
            excess = false;
            if (now - cut_said >= pdMS_TO_TICKS(CUT_SAY_MS)) {      /* (même retenue que pour les coupures) */
                LOG("btaudio", "retard de %lu ms après une rafale : %lu ms de son sautés", (unsigned long)(total / 48u),
                    (unsigned long)(drop / 48u));
                cut_said = now;
            }
        }
    } else {
        excess = false;
    }
    if (now - last_reg >= pdMS_TO_TICKS(100)) {
        last_reg = now;
        audio_out_regulate(audio_out_level() + level(), latency);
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
    st->target_ms = latency / 48u;
    st->trimmed = trimmed;
}
