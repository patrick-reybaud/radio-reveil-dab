/* Compare le décodeur RS C aux vecteurs reedsolo (gen_rs.py). */
#include <stdio.h>
#include <string.h>

#include "dab_rs.h"
#include "test.h"

int main(int argc, char **argv)
{
    FILE *f = fopen(argc > 1 ? argv[1] : "build/rs.bin", "rb");
    CHECK(f != NULL);
    uint8_t rec[242];
    int total = 0, fixed = 0, failed = 0;
    while (fread(rec, 1, sizeof(rec), f) == sizeof(rec)) {
        uint8_t cw[120];
        memcpy(cw, rec, 120);
        int r = dab_rs_decode(cw, 120);
        if (rec[120] == 0) {
            CHECK_EQ(r, rec[121]);
            CHECK(memcmp(cw, rec + 122, 120) == 0);
            fixed++;
        } else {
            CHECK_EQ(r, -1);
            CHECK(memcmp(cw, rec, 120) == 0);
            failed++;
        }
        total++;
    }
    fclose(f);

    /* Encodeur : parité identique à reedsolo via un aller-retour */
    uint8_t msg[120];
    for (int i = 0; i < 110; i++)
        msg[i] = (uint8_t)(i * 37 + 5);
    dab_rs_encode(msg, 110, msg + 110);
    CHECK_EQ(dab_rs_decode(msg, 120), 0);
    msg[3] ^= 0x55;
    msg[117] ^= 1;
    CHECK_EQ(dab_rs_decode(msg, 120), 2);
    CHECK_EQ(msg[3], (uint8_t)(3 * 37 + 5));

    printf("rs: %d vecteurs (%d corrigés, %d non corrigeables) OK\n", total, fixed, failed);
    return test_failures != 0;
}
