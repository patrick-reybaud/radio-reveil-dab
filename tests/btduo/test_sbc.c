/* Longueur d'une trame SBC calculée par le module (esp32/main/sbclen.h) face au vrai encodeur de BTstack
 * (Bluedroid), pour toutes les configurations qu'une enceinte peut demander. Et ce qui arrêtait le module
 * à la première trame (poste du 26/12/2026) : cet encodeur répond zéro tant qu'il n'a rien encodé. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "classic/btstack_sbc_bluedroid.h"
#include "sbclen.h"

/* ce que BTstack attend du banc (stubs/btstack_config.h) */
void banc_assert(const char *file, int line)
{
    printf("ÉCHEC assertion de BTstack, %s:%d\n", file, line);
    exit(1);
}
void hci_dump_log(int level, const char *fmt, ...) { (void)level, (void)fmt; }

int main(void)
{
    static const uint8_t blocks[] = {4, 8, 12, 16}, subbands[] = {4, 8};
    static const btstack_sbc_channel_mode_t modes[] = {SBC_CHANNEL_MODE_MONO, SBC_CHANNEL_MODE_DUAL_CHANNEL, SBC_CHANNEL_MODE_STEREO,
                                                       SBC_CHANNEL_MODE_JOINT_STEREO};
    int checks = 0, fails = 0, zero = 0;
    for (unsigned b = 0; b < 4; b++)
        for (unsigned s = 0; s < 2; s++)
            for (unsigned m = 0; m < 4; m++)
                for (int alloc = 0; alloc < 2; alloc++)
                    for (int bp = 2; bp <= 53; bp++) {
                        static btstack_sbc_encoder_bluedroid_t ctx;
                        static int16_t pcm[16 * 8 * 2];
                        static uint8_t out[2048];
                        const btstack_sbc_encoder_t *e = btstack_sbc_encoder_bluedroid_init_instance(&ctx);
                        e->configure(&ctx, SBC_MODE_STANDARD, blocks[b], subbands[s], (btstack_sbc_allocation_method_t)alloc, 44100,
                                     (uint8_t)bp, modes[m]);
                        zero += e->sbc_buffer_length(&ctx) == 0;
                        for (unsigned i = 0; i < sizeof pcm / sizeof pcm[0]; i++)
                            pcm[i] = (int16_t)(i * 7919);
                        e->encode_signed_16(&ctx, pcm, out);
                        unsigned real = e->sbc_buffer_length(&ctx), ours = sbc_frame_len(blocks[b], subbands[s], modes[m], (uint8_t)bp);
                        checks++;
                        if (real != ours && fails++ < 8)
                            printf("ÉCHEC blocs %u, sous-bandes %u, mode %d, bitpool %d : encodeur %u, calculé %u\n", blocks[b],
                                   subbands[s], modes[m], bp, real, ours);
                    }
    printf("trames SBC : %d configurations, %d échec(s) ; longueur nulle avant la première trame : %d\n", checks, fails, zero);
    return fails || zero != checks;
}
