#include "slide.h"

#include <string.h>

#include "FreeRTOS.h"
#include "log.h"
#include "lvgl.h"
#include "semphr.h"
#include "src/libs/lodepng/lodepng.h"
#include "src/libs/tjpgd/tjpgd.h"

#define RAW_MAX (64 * 1024)

static uint8_t raw[RAW_MAX] __attribute__((section(".sdram"), aligned(32)));
static size_t raw_len;
static bool raw_png;
static uint32_t raw_seq, decoded_seq;
static SemaphoreHandle_t lock;

static uint16_t pixels[SLIDE_MAX_W * SLIDE_MAX_H] __attribute__((section(".sdram"), aligned(32)));
static uint16_t img_w, img_h;
static bool have_img;

void slide_init(void)
{
    lock = xSemaphoreCreateMutex();
}

bool slide_submit(bool png, const uint8_t *data, size_t len)
{
    if (len > RAW_MAX || len < 8)
        return false;
    xSemaphoreTake(lock, portMAX_DELAY);
    memcpy(raw, data, len);
    raw_len = len;
    /* le type annoncé n'est pas toujours fiable : on regarde la signature */
    raw_png = png || (data[0] == 0x89 && data[1] == 'P');
    raw_seq++;
    xSemaphoreGive(lock);
    return true;
}

static inline uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)((r & 0xF8) << 8 | (g & 0xFC) << 3 | b >> 3);
}

/* --- JPEG (tjpgd) --- */
typedef struct {
    size_t pos;
    uint16_t w, h;
} jpg_ctx_t;

static size_t jpg_in(JDEC *jd, uint8_t *buf, size_t n)
{
    jpg_ctx_t *c = jd->device;
    if (c->pos + n > raw_len)
        n = raw_len - c->pos;
    if (buf)
        memcpy(buf, &raw[c->pos], n);
    c->pos += n;
    return n;
}

static int jpg_out(JDEC *jd, void *bitmap, JRECT *r)
{
    jpg_ctx_t *c = jd->device;
    const uint8_t *p = bitmap;
    for (unsigned y = r->top; y <= r->bottom; y++) {
        for (unsigned x = r->left; x <= r->right; x++, p += 3) {
            if (x < c->w && y < c->h)
                pixels[y * c->w + x] = rgb565(p[0], p[1], p[2]);
        }
    }
    return 1;
}

static bool decode_jpeg(void)
{
    static uint8_t work[4096] __attribute__((aligned(4)));
    JDEC jd;
    jpg_ctx_t c = {0};
    if (jd_prepare(&jd, jpg_in, work, sizeof work, &c) != JDR_OK)
        return false;
    c.w = jd.width > SLIDE_MAX_W ? SLIDE_MAX_W : jd.width;
    c.h = jd.height > SLIDE_MAX_H ? SLIDE_MAX_H : jd.height;
    memset(pixels, 0, sizeof pixels);
    if (jd_decomp(&jd, jpg_out, 0) != JDR_OK)
        return false;
    img_w = c.w;
    img_h = c.h;
    return true;
}

/* --- PNG (lodepng) --- */
static bool decode_png(void)
{
    unsigned char *rgba = NULL;
    unsigned w, h;
    if (lodepng_decode32(&rgba, &w, &h, raw, raw_len) != 0 || !rgba)
        return false;
    img_w = w > SLIDE_MAX_W ? SLIDE_MAX_W : (uint16_t)w;
    img_h = h > SLIDE_MAX_H ? SLIDE_MAX_H : (uint16_t)h;
    for (unsigned y = 0; y < img_h; y++)
        for (unsigned x = 0; x < img_w; x++) {
            const uint8_t *p = &rgba[(y * w + x) * 4];
            /* transparence composée sur fond noir */
            pixels[y * img_w + x] = rgb565(p[0] * p[3] / 255, p[1] * p[3] / 255, p[2] * p[3] / 255);
        }
    lv_free(rgba);
    return true;
}

bool slide_get(const uint16_t **px, uint16_t *w, uint16_t *h)
{
    if (raw_seq != decoded_seq) {
        xSemaphoreTake(lock, portMAX_DELAY);
        decoded_seq = raw_seq;
        bool ok = raw_png ? decode_png() : decode_jpeg();
        xSemaphoreGive(lock);
        if (ok)
            have_img = true;
        else
            LOGW("slide", "image %s illisible (%u octets)", raw_png ? "PNG" : "JPEG", (unsigned)raw_len);
    }
    if (!have_img)
        return false;
    *px = pixels;
    *w = img_w;
    *h = img_h;
    return true;
}
