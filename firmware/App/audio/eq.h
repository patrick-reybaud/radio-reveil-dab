/* Égaliseur du haut-parleur du poste. Portable : carte, simulateur et essai sur Mac
 * (make -C tests/egaliseur).
 *
 * Le haut-parleur est seul et l'ampli mono : les deux voies sont d'abord additionnées. Viennent
 * ensuite six filtres au plus, puis un limiteur qui empêche la saturation quand un filtre relève le
 * son à fort volume :
 *   - le préréglage (jusqu'à quatre filtres, table eq_presets.h, calculée par tools/egalisation.py à
 *     partir du haut-parleur et du coffret) ;
 *   - « Graves » et « Aigus », réglés par l'utilisateur ;
 *   - la compensation à bas volume, qui s'ajoute à ces deux derniers.
 * Étude et valeurs : docs/EGALISEUR.md.
 */
#ifndef EQ_H
#define EQ_H

#include <stdbool.h>
#include <stdint.h>

#define EQ_TONE_MAX 6           /* « Graves » et « Aigus » : de -6 à +6 dB */
#define EQ_LOUD_VOLUME 50       /* la compensation à bas volume agit sous ce volume (0..100) */

typedef enum { EQ_NONE, EQ_HP, EQ_PK, EQ_LS, EQ_HS } eq_kind_t;   /* passe-haut, cloche, plateaux */

typedef struct {
    uint8_t kind;               /* eq_kind_t */
    float hz, q, db;
} eq_filter_t;

typedef struct {
    const char *name, *hint;
    uint8_t n;
    eq_filter_t f[4];
} eq_preset_t;

/* Ce que l'utilisateur choisit (settings.h) */
typedef struct {
    uint8_t preset;             /* EQ_NORMAL … (eq_presets.h) */
    int8_t bass, treble;        /* dB */
    bool loudness;              /* graves et aigus relevés à bas volume */
} eq_user_t;

uint8_t eq_preset_count(void);
const char *eq_preset_name(uint8_t preset);
const char *eq_preset_hint(uint8_t preset);

/* Calcule les filtres pour ces réglages, ce volume (0..100) et cette fréquence d'échantillonnage.
 * Hors interruption ; un seul appelant à la fois. Sans effet si rien ne change. */
void eq_set(const eq_user_t *u, uint8_t volume, uint32_t fs);
/* Traite sur place n trames stéréo entrelacées : somme des deux voies, filtres, limiteur, et le
 * résultat sur les deux voies. Appelée par l'interruption de la sortie audio. */
void eq_process(int16_t *frames, uint32_t n);
/* Gain des filtres à la fréquence f (dB), pour tracer la courbe : mêmes calculs que eq_set */
float eq_response_db(const eq_user_t *u, uint8_t volume, float f);
/* Réduction appliquée par le limiteur en ce moment (dB, 0 = aucune) */
float eq_limiter_db(void);
/* Nombre de fois où les filtres ont dû être remis à zéro (valeur aberrante) : doit rester à 0 */
uint32_t eq_resets(void);

#endif
