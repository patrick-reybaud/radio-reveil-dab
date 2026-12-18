/* Préréglages de l'égaliseur. Fichier généré par tools/egalisation.py --ecrire : ne pas le modifier
 * à la main, changer la table PRESETS du script. */
#ifndef EQ_PRESETS_H
#define EQ_PRESETS_H

enum { EQ_NORMAL, EQ_BASS, EQ_VOICE, EQ_MUSIC, EQ_NIGHT, EQ_FLAT, EQ_PRESET_COUNT };

static const eq_preset_t eq_presets[EQ_PRESET_COUNT] = {
    {"Normal",
     "Corrige la résonance du coffret et protège le haut-parleur.",
     2, {{EQ_HP, 88.0f, 0.71f, 0.0f}, {EQ_PK, 175.0f, 1.5f, -5.0f}}},
    {"Basses +",
     "Grave renforcé de 100 à 250 Hz, là où le coffret en donne.",
     3, {{EQ_HP, 94.0f, 0.71f, 0.0f}, {EQ_PK, 175.0f, 1.5f, -1.0f}, {EQ_PK, 130.0f, 1.2f, 3.5f}}},
    {"Voix",
     "Paroles plus nettes : grave allégé, présence relevée.",
     3, {{EQ_HP, 120.0f, 0.71f, 0.0f}, {EQ_PK, 175.0f, 1.5f, -6.5f}, {EQ_PK, 2800.0f, 0.8f, 3.0f}}},
    {"Musique",
     "Grave un peu plus plein, aigu plus aéré.",
     3, {{EQ_HP, 88.0f, 0.71f, 0.0f}, {EQ_PK, 175.0f, 1.5f, -3.5f}, {EQ_HS, 7000.0f, 0.71f, 2.5f}}},
    {"Nuit",
     "Grave et aigu adoucis, pour écouter bas sans gêner.",
     4, {{EQ_HP, 100.0f, 0.71f, 0.0f}, {EQ_PK, 175.0f, 1.5f, -6.5f}, {EQ_LS, 250.0f, 0.71f, -3.0f}, {EQ_HS, 5000.0f, 0.71f, -3.0f}}},
    {"Sans correction",
     "Aucun filtre : le son d'avant la version 0.6.",
     0, {{EQ_NONE, 0, 0, 0}}},
};

/* Réglages de l'utilisateur, ajoutés à tout préréglage */
#define EQ_BASS_HZ 170.0f
#define EQ_BASS_Q 1.2f
#define EQ_TREBLE_HZ 5000.0f
#define EQ_TREBLE_Q 0.71f
#define EQ_LOUD_BASS_DB 6.0f
#define EQ_LOUD_TREBLE_DB 3.0f

#endif
