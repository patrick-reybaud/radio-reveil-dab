#include "c100.h"

#include <string.h>

#include "FreeRTOS.h"
#include "log.h"
#include "task.h"
#include "usbh_c100.h"

enum {
    CMD_ECHO = 0x00,
    CMD_VERSION = 0x01,
    CMD_IDENTIFY = 0x02,
    CMD_POWER = 0x10,
    CMD_MSC_READ = 0x40,
    CMD_MSC_SIZE = 0x41,
    CMD_STREAM = 0x43,
    CMD_FIC_READ = 0x44,
    CMD_STATUS = 0x46,
    CMD_TUNE = 0x48,
    CMD_START_AUDIO = 0x49,
    CMD_STOP = 0x58,
    CMD_DUAL_INIT = 0x59,
};

const dab_channel_t dab_channels[] = {
    {"5A", 174928},  {"5B", 176640},  {"5C", 178352},  {"5D", 180064},  {"6A", 181936},  {"6B", 183648},
    {"6C", 185360},  {"6D", 187072},  {"7A", 188928},  {"7B", 190640},  {"7C", 192352},  {"7D", 194064},
    {"8A", 195936},  {"8B", 197648},  {"8C", 199360},  {"8D", 201072},  {"9A", 202928},  {"9B", 204640},
    {"9C", 206352},  {"9D", 208064},  {"10A", 209936}, {"10N", 210096}, {"10B", 211648}, {"10C", 213360},
    {"10D", 215072}, {"11A", 216928}, {"11N", 217088}, {"11B", 218640}, {"11C", 220352}, {"11D", 222064},
    {"12A", 223936}, {"12N", 224096}, {"12B", 225648}, {"12C", 227360}, {"12D", 229072}, {"13A", 230784},
    {"13B", 232496}, {"13C", 234208}, {"13D", 235776}, {"13E", 237488}, {"13F", 239200},
};
const int dab_channel_count = sizeof dab_channels / sizeof dab_channels[0];

/* Réponse la plus longue : MSC (4 + 1024) arrondie à 64 */
static uint8_t reply[1088] __attribute__((aligned(4)));
static uint8_t fw;
static char ident[4];
static uint32_t tuned_khz;      /* dernier ordre d'accord auquel il a répondu, 0 = aucun */

/* Transaction : renvoie la longueur reçue si la réponse est bien cmd | 0x80, -1 sinon. */
static int xfer(const uint8_t *cmd, uint16_t len, uint16_t reply_len, uint32_t timeout)
{
    uint16_t size = reply_len < 64 ? 64 : reply_len;
    int n = c100_xfer(cmd, len, reply, size, timeout);
    if (n < 1)
        return -1;
    if (reply[0] != (cmd[0] | 0x80)) {
        /* Réponse tardive d'une commande précédente : on relit une fois */
        n = c100_xfer(cmd, len, reply, size, timeout);
        if (n < 1 || reply[0] != (cmd[0] | 0x80)) {
            LOGW("c100", "réponse invalide à 0x%02x : %02x %02x %02x %02x", cmd[0], reply[0], reply[1], reply[2],
                reply[3]);
            return -1;
        }
    }
    return n;
}

static int xfer4(uint8_t c, uint8_t a, uint8_t b, uint8_t d, uint16_t reply_len, uint32_t timeout)
{
    uint8_t cmd[4] = {c, a, b, d};
    return xfer(cmd, 4, reply_len, timeout);
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = v;
    p[1] = v >> 8;
    p[2] = v >> 16;
    p[3] = v >> 24;
}

bool c100_init(void)
{
    tuned_khz = 0;
    if (xfer4(CMD_ECHO, 0, 0, 0, 4, 8000) < 4 || memcmp(&reply[1], "DAB", 3) != 0)
        return false;
    if (xfer4(CMD_VERSION, 0, 0, 0, 4, 10000) < 4)
        return false;
    fw = reply[3];
    if (xfer4(CMD_IDENTIFY, 0, 0, 0, 5, 10000) < 4)
        return false;
    memcpy(ident, &reply[1], 3);
    ident[3] = 0;
    if (strcmp(ident, "C2D") == 0) {
        xfer4(CMD_POWER, 0, 0, 1, 4, 8000);
        xfer4(CMD_DUAL_INIT, 0, 0, 0, 2, 8000);
    }
    LOG("c100", "firmware %u, identité %s", fw, ident);
    return true;
}

uint8_t c100_fw(void)
{
    return fw;
}

const char *c100_ident(void)
{
    return ident;
}

bool c100_stream(bool on)
{
    if (!on && fw <= 4)
        return xfer4(CMD_MSC_SIZE, 0, 0, 0, 4, 2000) > 0;
    uint8_t cmd[5] = {CMD_STREAM, 0, 0, on ? 1 : 0, 0};
    return xfer(cmd, 5, 4, 2000) > 0;
}

static uint8_t tune_reply[4];

void c100_tune_reply(uint8_t out[4])
{
    memcpy(out, tune_reply, sizeof tune_reply);
}

uint32_t c100_khz(void)
{
    return tuned_khz;
}

bool c100_tune(uint32_t khz, int attempts)
{
    c100_stream(false);
    if (khz != tuned_khz)
        tuned_khz = 0;
    memset(tune_reply, 0, sizeof tune_reply);
    for (int i = 0; i < attempts; i++) {
        uint8_t cmd[6] = {CMD_TUNE, 0};
        put32(&cmd[2], khz);
        if (xfer(cmd, 6, 5, 5000) < 2)
            return false;
        memcpy(tune_reply, &reply[1], sizeof tune_reply);
        tuned_khz = khz;
        if (reply[1] == 1)
            return true;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return false;
}

bool c100_status(c100_status_t *st)
{
    bool dual = strcmp(ident, "C2D") == 0;
    if (xfer4(CMD_STATUS, 0, 0, 0, dual ? 14 : 12, 2000) < 10)
        return false;
    st->msc = reply[2] | reply[3] << 8;
    st->fic = reply[4] | reply[5] << 8;
    st->pkt = reply[6] | reply[7] << 8;
    st->signal = reply[8] | reply[9] << 8;
    return true;
}

bool c100_read_fic(uint8_t fic[C100_FIC_LEN])
{
    if (xfer4(CMD_FIC_READ, 0, C100_FIC_LEN & 0xFF, C100_FIC_LEN >> 8, C100_FIC_LEN + 4, 2000) < C100_FIC_LEN + 4)
        return false;
    memcpy(fic, &reply[4], C100_FIC_LEN);
    return true;
}

int c100_read_msc(uint8_t *out, uint16_t n)
{
    if (n > C100_MSC_MAX)
        n = C100_MSC_MAX;
    uint8_t cmd[4] = {CMD_MSC_READ, 0, n & 0xFF, n >> 8};
    int len = xfer(cmd, 4, n + 4, 2000);
    if (len < 4)
        return -1;
    uint16_t m = reply[2] | reply[3] << 8;
    if (m > n || m > len - 4)
        m = len - 4 < n ? (uint16_t)(len - 4) : n;
    memcpy(out, &reply[4], m);
    return m;
}

bool c100_start_audio(uint32_t khz, uint16_t bitrate, uint8_t subch)
{
    c100_stream(false);
    uint8_t cmd[10] = {CMD_START_AUDIO, 0};
    put32(&cmd[2], khz);
    cmd[6] = bitrate;
    cmd[7] = bitrate >> 8;
    cmd[8] = subch;
    cmd[9] = 1;
    if (xfer(cmd, 10, 5, 2000) < 1)
        return false;
    if (strcmp(ident, "C2D") == 0) {
        uint16_t sz = bitrate * 3;
        xfer4(CMD_MSC_SIZE, 0, sz & 0xFF, sz >> 8, 4, 2000);
    }
    return c100_stream(true);
}

bool c100_stop(void)
{
    tuned_khz = 0;
    c100_stream(false);
    return xfer4(CMD_STOP, 0, 0, 0, 2, 8000) > 0;
}
