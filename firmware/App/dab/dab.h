/* Bibliothèque DAB/DAB+ portable (C99, sans allocation dynamique ni dépendance système).
 *
 * Modules :
 *   dab_crc        CRC-16 CCITT et fire code
 *   dab_rs         Reed-Solomon RS(120,110)
 *   dab_charset    jeux de caractères DAB → UTF-8
 *   dab_fic        FIC : ensemble, services, débits, labels, PTy, heure UTC
 *   dab_superframe superframes DAB+ → AU AAC (+ ADTS / AudioSpecificConfig pour FAAD2)
 *   dab_pad        PAD : DLS, DL Plus, diaporama MOT
 *
 * Utilisation type dans la tâche radio (une seule tâche appelle chaque objet, pas de verrou
 * interne ; les structures sont volumineuses, à placer en statique, pas sur la pile) :
 *
 *   static dab_ensemble_t ens;  static dab_sf_t sf;  static dab_pad_t pad;
 *
 *   dab_fic_init(&ens);
 *   // FIC : 384 octets lus sur le dongle (commande 0x44), toutes les ~24 ms
 *   if (dab_fic_feed(&ens, fic, DAB_FIC_LEN)) { ...nouvelle info... }
 *   if (ens.has_time && ens.time_seq != last_seq) { last_seq = ens.time_seq; clock_set_utc(ens.utc, ens.utc_ms, true); }
 *   if (dab_fic_complete(&ens)) { n = dab_fic_audio_services(&ens, list, 64); ... }
 *
 *   // Lecture d'un service DAB+ de débit b kbit/s
 *   dab_sf_init(&sf, b, on_au, NULL);
 *   dab_pad_init(&pad, &(dab_pad_callbacks_t){ on_dls, on_slide, NULL });
 *   dab_sf_feed(&sf, msc, b * 3);           // un CIF de 24 ms
 *
 *   static void on_au(void *ctx, const uint8_t *au, size_t len, const dab_sf_format_t *fmt)
 *   {
 *       if (format changé) {                // dac, sbr, ps, channels
 *           uint8_t asc[4];
 *           size_t n = dab_sf_asc(fmt, asc);
 *           NeAACDecInit2(dec, asc, n, &rate, &ch);   // trames de 960 échantillons
 *       }
 *       pcm = NeAACDecDecode(dec, &info, (uint8_t *)au, len);
 *       dab_pad_feed_au(&pad, au, len);     // ou plus tard, à la relecture du tampon différé
 *   }
 *
 * Les callbacks on_dls / on_slide sont appelés depuis dab_pad_feed_au ; les pointeurs reçus
 * ne restent valides que pendant l'appel (copier le texte, décoder l'image aussitôt).
 * dab_pad_reset() et dab_fic_init() à chaque changement de station / de multiplex.
 */
#ifndef DAB_H
#define DAB_H

#include "dab_charset.h"
#include "dab_crc.h"
#include "dab_fic.h"
#include "dab_pad.h"
#include "dab_rs.h"
#include "dab_superframe.h"

#endif
