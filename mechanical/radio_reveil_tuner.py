# -*- coding: utf-8 -*-
"""
Radio-réveil DAB+ : version « Tuner 1975 » (concept A), FreeCAD (Spreadsheet + Sketcher + PartDesign).

Construction :
  - U en bois massif de 18 mm (teck depuis le 14/12/2026, chêne auparavant) assemblé d'onglet à 45° : le dessus et les deux côtés se rejoignent
    en coupe d'onglet aux deux angles du haut (onglets remis le 07/12/2026 à la demande de
    l'utilisateur, après les coupes droites du 06/12), arêtes du haut arrondies à cheval sur
    l'onglet ; planche du bas cachée entre les côtés, de t_b mm au-dessus du plan Z = 0 (bas des
    panneaux) et de t_bs mm en dessous : avec t_bs > 0, le boîtier descend sous les panneaux ;
    t_bh mm de surépaisseur au-dessus de t_b, que la variante entaille là où les pièces descendent ;
  - façade et dos en circuit imprimé FR4 de 1,6 mm (Dibond de 3 mm jusqu'au 06/12/2026), montés de la
    même façon : chacun repose dans une feuillure de 7 mm de large et 3,6 mm de profondeur, en retrait
    de 2 mm, descend jusqu'en bas
    et se visse par six vis noires à tête cylindrique six pans creux : quatre aux coins, une au
    milieu de chaque grand côté.
    Les deux vis de coin du haut de chaque panneau ont leur axe dans le plan de l'onglet (perçages
    des panneaux JLCPCB inchangés) ; les autres sont chacune dans une seule planche. Tous les
    composants se fixent aux panneaux ;
  - quatre pieds en caoutchouc vissés sous la planche du bas ;
  - Discovery tenue par les 4 vis de son écran, avec des cales de 2,0 mm (1,6 + 2,0 = 3,6 mm =
    hauteur du verre : le verre affleure la façade) ; bouton marche/arrêt de panneau Ø12 dans la
    façade, au-dessus de l'écran, câblé en parallèle du bouton bleu B1 de la carte ;
  - zonage CEM sur le dos : à gauche (derrière le HP) l'audio et le DAB, à droite le secteur et le
    numérique.

Les fonctions communes (esquisses contraintes, HP, IRM-30, ampli, ESP32, convertisseur, DXF) sont
dans radio_lib.py, à côté de cette macro.

Repère : X = largeur (0 = face extérieure du côté gauche), Y = profondeur (0 = chant avant du bois),
Z = hauteur (0 = dessous du bois).

Lancement :
  - dans FreeCAD : Macro > Macros… > Exécuter (construit le document, sans les exports) ;
  - en ligne de commande, depuis ce dossier :
      freecadcmd -c "exec(open('radio_reveil_tuner.py').read())"
    écrit radio_reveil_tuner.FCStd, .step et dibond_tuner.dxf.
"""
import importlib
import json
import hashlib
import math
import os
import sys

import FreeCAD as App
import Part
from FreeCAD import Vector as V

HERE = os.path.dirname(os.path.abspath(__file__)) if "__file__" in globals() else os.getcwd()
if HERE not in sys.path:
    sys.path.insert(0, HERE)
import radio_lib  # noqa: E402  (fonctions communes, à côté de cette macro)
importlib.reload(radio_lib)   # FreeCAD garde les modules en mémoire d'une exécution à l'autre
from radio_lib import (Sk, origin, plane, pad, pocket, polar, eval_expr, prim, at, container, box_at, feat,  # noqa: E402
                       rounded_box, terminal_block, build_speaker, build_irm30, build_dcdc, build_ampli, build_esp32,
                       build_disco_simple, face_outline, write_dxf, out_dir, DISCO_STEP)

DOC_NAME = "RadioReveilTuner"

PARAMS = [
    ("# Bois et Dibond", None, ""),
    ("t_w", "18", "planches du U (dessus et côtés), assemblées d'onglet à 45° aux deux angles du haut"),
    ("Dw", "122", "profondeur du bois = profondeur hors tout (façade et dos en retrait dans des feuillures)"),
    ("rb", "7", "feuillures avant et arrière : largeur (la façade et le dos y reposent ; cadre bois visible = t_w - rb)"),
    ("rec", "2", "retrait des panneaux ; feuillure de 3,6 mm de profondeur avec les panneaux de 1,6 mm"),
    ("r_top", "8", "arrondi des deux arêtes du haut (défonceuse, après collage), à cheval sur l'onglet : chaque planche en porte la moitié"),
    ("t_b", "12", "planche du bas, entre les côtés, cachée derrière la façade et le dos : son dessus est à t_b au-dessus du plan Z = 0 (bas des panneaux)"),
    ("t_bs", "0", "surépaisseur de la planche du bas sous le plan Z = 0 : la planche fait t_b + t_bs, les côtés descendent d'autant, les pieds sont dessous ; 0 = boîtier de la base"),
    ("t_bh", "0", "surépaisseur de la planche du bas au-dessus de t_b : la planche fait t_b + t_bs + t_bh ; les pièces restent cotées depuis t_b, la variante entaille la surépaisseur là où elles descendent ; 0 = boîtier de la base"),
    ("t_d", "1.6", "épaisseur des panneaux avant et arrière : circuits imprimés FR4 de 1,6 mm, l'épaisseur courante de JLCPCB (choix de "
                   "l'utilisateur du 07/12/2026 : le 2,0 mm coûtait 33,60 $ de plus par panneau ; Dibond de 3 mm auparavant)"),
    ("panel_screw", "12", "vis à bois Ø3 des panneaux, longueur sous tête : 10,4 mm dans le bois avec des panneaux de 1,6 mm (16 était trop long)"),
    ("gap", "0.5", "jeu des pièces Dibond dans le tube"),
    ("bay_spk", "88", "baie du HP ; variante compacte, largeur totale 260,5 mm"),
    ("mid", "3", "écart entre la baie du HP et celle de la carte"),
    ("play", "2", "jeu de la carte dans sa baie"),
    ("board_z0", "=t_b + 1", "bas du PCB de la carte, 1 mm au-dessus de la planche du bas"),
    ("mtop", "12", "façade visible au-dessus du verre"),
    ("h_min", "159", "dégagement des entretoises ESP32 au-dessus de l'alimentation basse"),
    ("# Carte STM32H747I-DISCO (modèle SolidWorks)", None, ""),
    ("pcb_w", "127", "PCB principal"), ("pcb_h", "88", ""), ("pcb_t", "1.5748", ""),
    ("conn_over", "2.5", "connecteur qui dépasse du PCB"),
    ("glass_to_pcb", "13.1748", "face du verre -> face avant du PCB principal"),
    ("back_comp", "9", "composants au dos du PCB principal"),
    ("glass_larg", "106.9", "verre de l'écran : largeur, relevé utilisateur du 06/12/2026 (106,66 dans le modèle SolidWorks)"),
    ("glass_haut", "59.7", "verre : hauteur, relevé utilisateur (59,73 dans le modèle)"),
    ("glass_xc", "-0.6", "axe du verre / centre du PCB, repère carte (modèle SolidWorks) ; le verre relevé est centré sur cet axe"),
    ("glass_x0", "=glass_xc - glass_larg / 2", "verre (repère carte)"), ("glass_x1", "=glass_xc + glass_larg / 2", ""),
    ("glass_z1", "15.73", "bord du verre du côté des vis les plus proches (le bas, écran en haut), modèle SolidWorks : la hauteur relevée part de ce bord"),
    ("glass_z0", "=glass_z1 - glass_haut", ""),
    ("act_dy", "-14.13", "centre zone active / centre PCB, Z carte"), ("act_dx", "-0.6", ""),
    ("screw_pitch_x", "116.5", "4 vis de l'écran : entraxe horizontal, relevé utilisateur du 06/12/2026 (116,84 dans le modèle SolidWorks)"),
    ("screw_pitch_z", "37.5", "entraxe vertical, relevé utilisateur (37,70 dans le modèle)"),
    ("screw_edge", "5", "axe des deux vis du bas à cette distance au-dessus du bas de l'écran, relevé utilisateur (5,22 dans le modèle) ; "
                        "écran en haut, le bas de l'écran est le bord glass_z1 du verre"),
    ("screw_dx", "=screw_pitch_x / 2", "vis de l'écran : X = screw_xc ± screw_dx"),
    ("screw_z2", "=glass_z1 - screw_edge", "vis du bas, repère carte"), ("screw_z1", "=screw_z2 - screw_pitch_z", "vis du haut, repère carte"),
    ("screw_hole", "3.4", "perçage des vis d'écran : passage M3 comme le reste de la visserie ; montage de la carte à redéfinir par l'utilisateur"),
    ("glass_h", "3.6", "le verre dépasse le PCB écran de cette hauteur"),
    ("cale_d", "9", "cales sous les vis d'écran, Ø ext"),
    ("disco_rot", "180", "180 = écran en haut, boutons en bas"),
    ("win_clear", "0.3", "jeu fenêtre / verre"),
    ("glass_r", "5", "rayon des coins du verre : relevé utilisateur du 07/12/2026 sur une feuille de calibres R4 à R8 (4,25 dans le modèle "
                     "SolidWorks ; les 7,79 déduits d'une diagonale relevée de 117 mm étaient trop grands)"),
    ("win_r", "=glass_r + win_clear", "découpe arrondie au rayon du verre plus le jeu : win_clear tout autour du verre, coins compris"),
    ("# Bouton bleu B1 de la carte : il reste derrière la façade, qui n'est plus percée devant lui", None, ""),
    ("btn_dx", "21", "axe du bouton B1 à droite du perçage bas gauche de l'écran, vu de face : relevé utilisateur du 06/12/2026 (18,85 dans le modèle SolidWorks)"),
    ("btn_dz", "-26.5", "et sous ce perçage, relevé utilisateur (-25,27 dans le modèle)"), ("btn_cap", "10.06", "Ø du capuchon bleu, à retirer"),
    ("# Bouton marche/arrêt de façade : Gebildet 12 mm inox momentané, tête plate (Amazon B0811QKG1R, lot de 10)", None, ""),
    ("pb_d", "12", "Ø du corps fileté M12 x 0,75, annonce"),
    ("pb_hole", "=pb_d + 0.2", "perçage de la façade : 0,2 mm de jeu sur le filetage"),
    ("pb_head_d", "14", "Ø de la tête, lu sur l'annonce de la version noire du même bouton [À MESURER]"),
    ("pb_head_h", "2", "saillie de la tête plate devant la façade [À MESURER]"),
    ("pb_body", "15", "longueur du corps sous la tête, hors broches [À MESURER]"),
    ("pb_pins", "5", "2 broches à souder au bout du corps [À MESURER]"),
    ("pb_nut", "14", "écrou : cote sur plats [À MESURER]"), ("pb_nut_h", "3", "épaisseur de l'écrou [À MESURER]"),
    ("# Haut-parleur Visaton FRS 8 et grille emboutie", None, ""),
    ("spk_frame", "78", ""), ("spk_corner_r", "18", ""), ("spk_cut", "73", ""), ("spk_depth", "40", ""),
    ("spk_flange", "4.6", ""), ("spk_gasket", "2.6", ""), ("spk_basket", "71", ""), ("spk_mag", "60", ""),
    ("spk_mag_h", "15.5", ""), ("spk_hole_diag", "84", "4 lumières sur Ø84"),
    ("spk_screw", "3.4", "4 vis M3 à tête cylindrique, passage M3 comme le reste ; rondelle Ø7 sous l'écrou, sur la lumière du cadre"),
    ("grille_cut", "71", "ouverture confirmée par l'utilisateur ; grille seule par l'arrière"),
    ("grille_od", "78", "enveloppe provisoire du rebord métallique [À MESURER] ; anneau plastique Ø95 exclu"), ("grille_t", "0.8", "épaisseur du rebord métallique [À MESURER]"),
    ("grille_dome", "2.5", "flèche du bombé [À MESURER]"),
    ("# Alimentation", None, ""),
    ("irm30_l", "91", "IRM-30-12ST, plan fabricant"), ("irm30_body", "69.5", "enveloppe centrale à confirmer ; 80 est l'entraxe des fixations"), ("irm30_w", "39.5", ""), ("irm30_h", "28.5", ""),
    ("irm30_hole", "3.5", "4 trous de la semelle, relevé utilisateur du 06/12/2026"),
    ("irm30_hole_x", "5.5", "(91 - 80) / 2 : entraxe longitudinal 80, plan Mean Well confirmé par le relevé utilisateur"),
    ("irm30_hole_dy", "11.5", "entraxe transversal 23, confirmé par le relevé utilisateur"),
    ("dcdc_notch", "4", "convertisseur Bauer 12 -> 5 V : largeur des deux encoches des pattes, relevé utilisateur du 06/12/2026"),
    ("dcdc_pitch_min", "52.5", "entraxe utilisable dans les encoches : mini, relevé utilisateur"), ("dcdc_pitch_max", "59", "maxi, relevé utilisateur"),
    ("dcdc_pitch", "=(dcdc_pitch_min + dcdc_pitch_max) / 2", "entraxe des 2 perçages du dos : milieu de la plage, ±3,25 mm de rattrapage"),
    ("dcdc_l", "=dcdc_pitch_max + dcdc_notch", "longueur avec les pattes : hypothèse d'une vis entièrement engagée à l'entraxe maxi [À MESURER]"),
    ("dcdc_body", "45", "corps [À MESURER]"), ("dcdc_w", "27", "[À MESURER]"), ("dcdc_h", "14", "[À MESURER]"), ("dcdc_ear_t", "1.5", "épaisseur des pattes [À MESURER]"),
    ("fuse_d", "12.7", "porte-fusible de panneau à travers le dos, capuchon dehors : Ø du canon fileté, relevé utilisateur du 06/12/2026"),
    ("fuse_flat", "11", "cote entre les deux plats anti-rotation du canon, relevé utilisateur"),
    ("fuse_clear", "0.2", "jeu de la découpe du dos, sur le Ø et entre les plats"),
    ("fuse_nut", "15", "écrou : cote sur plats [À MESURER]"),
    ("fuse_cap_d", "15", "capuchon [À MESURER]"), ("fuse_body", "30", "corps à l'intérieur [À MESURER]"), ("fuse_cap", "15", "capuchon à l'extérieur [À MESURER]"),
    ("c8_cut_w", "20", "découpe C8 dans le dos [À MESURER]"), ("c8_cut_h", "13.5", ""), ("c8_pitch", "28", "entraxe des 2 trous de la bride, relevé utilisateur du 06/12/2026"),
    ("c8_hole", "2.5", "Ø des trous de la bride, relevé utilisateur : vis M2,5 (M3 ne passe pas)"), ("c8_fix_d", "2.7", "perçage du dos pour M2,5"),
    ("c8_body_w", "36", "contour de la bride [À MESURER]"), ("c8_body_h", "20", ""), ("c8_body_in", "16", "C8 : corps + cosses à l'intérieur"),
    ("# Autres modules", None, ""),
    ("amp_w", "35", "TPA3118 : contour du PCB [À MESURER]"), ("amp_d", "45", "[À MESURER]"), ("amp_h", "12", "[À MESURER]"),
    ("amp_pitch_x", "29", "entraxe des 4 trous sur la largeur du PCB, relevé utilisateur du 06/12/2026"),
    ("amp_pitch_z", "40", "entraxe sur la longueur du PCB, relevé utilisateur ; motif centré sur le contour"),
    ("amp_hole", "3.1", "Ø des trous du PCB, relevé utilisateur : M3 sans jeu"),
    ("amp_so", "8", "entretoises de l'ampli sur le dos : 8 mm, pour que les deux vis M3 x 5 opposées ne s'y rencontrent pas (6 mm du temps des panneaux de 3 mm)"),
    ("esp_d", "82", "ESP32-Audio-Kit V2.2 : longueur du PCB, mesurée (relevé MAPA du 26/11/2026)"),
    ("esp_w", "68", "largeur du PCB, mesurée"), ("esp_t", "1.6", ""), ("esp_r", "1", "rayon des coins du PCB, estimé"),
    ("esp_ant", "6", "le module ESP32-A1S (antenne) dépasse du bord arrière du PCB"),
    ("esp_hole", "3.2", "4 trous M3 du PCB"), ("esp_hole_in", "3.5", "axe des trous à 3,5 mm des bords : entraxes 75 x 61, mesurés"),
    ("esp_pad", "6", "pastille d'appui des entretoises autour des trous"),
    ("esp_so_d", "5", "Ø des entretoises, inférieur à la pastille"),
    ("esp_comp", "8.5", "composant le plus haut (barrette GPIO), hauteur estimée"),
    ("esp_below", "4", "soudures traversantes : hauteur à laisser libre sous le PCB"),
    ("esp_standoff", "20", "entretoises courtes, plus rien sous la carte ; 20 mm laissent brancher une fiche micro-USB au-dessus du convertisseur voisin"),
    ("dongle_w", "50.5", "longueur PCB nu DAB+ hors connectique, relevé utilisateur"), ("dongle_d", "17", "largeur PCB, relevé utilisateur"),
    ("dongle_t", "1.6", "épaisseur PCB [À MESURER]"), ("dongle_gap", "1", "garde provisoire entre le dos et le PCB : fixation non définie"),
    ("dongle_pitch_x", "45.2", "entraxe longitudinal des encoches, relevé utilisateur"), ("dongle_pitch_z", "16", "entraxe transversal des encoches, relevé utilisateur"),
    ("dongle_notch", "2", "encoches de 2 mm, relevé utilisateur"),
    ("sma_hole", "6.5", "traversée SMA dans le dos"), ("sma_barrel", "21", "[À MESURER]"), ("ant_d", "8", "[À MESURER]"), ("ant_fold", "153", "antenne repliée [À MESURER]"),
    ("ant_deployed", "730.3", "longueur déployée annoncée Vecys B0FLPX9166 ; vue repliée uniquement"),
    ("# Évent bass-reflex Xuniu « 3-5 pouces » 35 x 80 mm (Amazon B07NY1P2GY, lot de 2)", None, ""),
    ("port_hole", "35", "perçage du dos : « diamètre du trou d'ouverture » de l'annonce [À VÉRIFIER sur la pièce]"),
    ("port_len", "80", "longueur annoncée, supposée hors tout, collerette comprise ; l'annonce admet jusqu'à 1 cm d'erreur [À MESURER]"),
    ("port_flange_d", "44", "« diamètre extérieur avant » : collerette, annonce"),
    ("port_tail_d", "33", "« diamètre extérieur de la queue », annonce"),
    ("port_flange_t", "2.5", "épaisseur de la collerette, non annoncée [À MESURER]"),
    ("port_bore", "30", "Ø intérieur, non annoncé : queue Ø33 moins 1,5 mm de paroi [À MESURER] ; il fixe l'accord"),
    ("# Pieds sourcing map 15 x 12 x 8 mm à visser (Amazon B09NKV9DC9, lot de 36)", None, ""),
    ("foot_d", "15", "Ø côté boîtier, annonce [À MESURER]"), ("foot_d2", "12", "Ø côté sol, annonce [À MESURER]"),
    ("foot_h", "8", "hauteur, annonce [À MESURER]"),
    ("foot_seat", "3.5", "caoutchouc et rondelle sous la tête de la vis, non annoncé [À MESURER] ; la vis entre de foot_screw - foot_seat dans le bois"),
    ("foot_screw", "10", "longueur sous tête des vis Ø3 fournies, annonce"),
    ("foot_inset", "15", "axe des pieds depuis les bords de la planche du bas"),
    ("# Valeurs calculées (ne pas modifier)", None, ""),
    ("flip", "=cos(disco_rot)", ""),
    ("bay_board", "=pcb_w + conn_over + 2 * play", "baie de la carte"),
    ("larg", "=2 * t_w + bay_spk + mid + bay_board", "largeur hors tout"),
    ("haut", "=ceil(max(h_min; board_z0 + pcb_h + mtop + t_w - rb; win_z + spk_frame / 2 + 0.5 + t_w))",
     "hauteur hors tout : marge au-dessus du verre, et cadre du HP dans le tube"),
    ("prof", "=Dw", "profondeur hors tout"),
    ("y_din", "=Dw - rec - t_d", "face intérieure du dos"), ("y_dout", "=Dw - rec", "face extérieure du dos"),
    ("x_mid", "=t_w + bay_spk + mid / 2", "limite entre la zone DAB/audio (gauche) et la zone secteur/numérique (droite)"),
    ("x_c", "=larg - t_w - play - pcb_w / 2", "centre du PCB, contre le côté droit"),
    ("z_c", "=board_z0 + pcb_h / 2", "centre du PCB en hauteur"),
    ("d_stack", "=glass_to_pcb + pcb_t + back_comp + 0.1", "épaisseur de l'empilement carte"),
    ("y_disco", "=rec + d_stack", "arrière de la carte"),
    ("win_z", "=z_c + flip * act_dy", "centre de l'écran"), ("win_xc", "=x_c + flip * act_dx", ""),
    ("win_x0", "=x_c + min(flip * glass_x0; flip * glass_x1) - win_clear", "fenêtre"),
    ("win_x1", "=x_c + max(flip * glass_x0; flip * glass_x1) + win_clear", ""),
    ("win_z0", "=z_c + min(flip * glass_z0; flip * glass_z1) - win_clear", ""),
    ("win_z1", "=z_c + max(flip * glass_z0; flip * glass_z1) + win_clear", ""),
    ("vis_z1", "=z_c + flip * screw_z1", "vis d'écran"), ("vis_z2", "=z_c + flip * screw_z2", ""),
    ("screw_xc", "=win_xc", "axe du motif des 4 vis : l'écran est centré sur les perçages, relevé utilisateur du 06/12/2026 "
                            "(dans le modèle SolidWorks le motif est centré sur le PCB, à 0,6 mm de l'axe du verre)"),
    ("btn_x", "=screw_xc - screw_dx + btn_dx", "bouton bleu B1 de la carte, derrière la façade, coté depuis le perçage bas gauche de l'écran (écran en haut)"),
    ("btn_z", "=min(vis_z1; vis_z2) + btn_dz", ""),
    ("pb_x", "=win_xc", "bouton de façade : centré au-dessus de l'écran"),
    ("pb_z", "=(win_z1 + haut - t_w + rb) / 2", "à mi-hauteur entre le verre et le haut de la façade visible"),
    ("spk_x", "=t_w + bay_spk / 2", "axe du HP"), ("spk_z", "=win_z", "HP aligné sur l'écran"),
    ("spk_hole_r", "=spk_hole_diag / 2 / sqrt(2)", ""),
    ("mag_back", "=rec + t_d + grille_t + spk_depth", "arrière de l'aimant, rebord de grille intercalé"),
    ("# Implantation sur le dos (vu de l'intérieur ; X comme la façade, Z = hauteur)", None, ""),
    ("amp_x", "=t_w + 7", "ampli classe D : bas gauche, fils HP courts"), ("amp_z", "=t_b + 10", ""),
    ("dongle_x", "=t_w + 7", "PCB DAB nu, en haut à gauche : emplacement réservé, fixation à définir"), ("dongle_z", "105", "38 mm au-dessus de l'ampli"),
    ("sma_x", "=dongle_x + dongle_w + 10", "traversée SMA, au bout du dongle"), ("sma_z", "=dongle_z + dongle_d / 2", ""),
    ("irm_x", "=larg - t_w - 39.5 - irm30_l", "IRM horizontal en bas, AC à droite, 12 V à gauche"), ("irm_z", "=t_b + 10", "10 mm au-dessus du bois du bas"),
    ("esp_x", "=larg - t_w - 10 - esp_d", "ESP32 en haut à droite, décalé en profondeur : bord des micro-USB (les jacks sont à esp_x + esp_d)"),
    ("esp_top", "=haut - t_w - 2", "antenne Wi-Fi tournée vers le bois du dessus"),
    ("esp_z", "=esp_top - esp_ant - esp_w", "bas du PCB : bord des boutons"),
    ("dcdc_x", "=irm_x", "convertisseur 5 V debout à gauche de l'ESP32, bord gauche aligné sur l'IRM : aucun module au-dessus de lui"),
    ("dcdc_z", "=(irm_z + irm30_w + haut - t_w - dcdc_l) / 2", "bas des pattes : centré entre l'IRM et le bois du dessus ; 12 V en bas, 5 V en haut"),
    ("c8_x", "=larg - t_w - 20.5", "C8 à droite du bornier AC, liaison secteur basse"), ("c8_z", "34", ""),
    ("fuse_x", "=c8_x", "porte-fusible conservé dans la zone basse, calibre à déterminer"), ("fuse_z", "54", ""),
    ("port_x", "=irm_x - 7.5 - port_tail_d / 2", "évent en bas, entre l'ampli et l'alimentation : 7,5 mm entre le tube et l'IRM pour les fils 12 V"),
    ("port_z", "=t_b + 1.5 + port_hole / 2", "perçage à 1,5 mm au-dessus de la planche du bas ; seul endroit où le tube entier passe à côté de l'aimant"),
    ("port_tip", "=y_din - (port_len - port_flange_t - t_d)", "bout intérieur du tube, en Y"),
]


def make_params(doc):
    ss = doc.addObject("Spreadsheet::Sheet", "Params")
    ss.set("A1", "Paramètre"); ss.set("B1", "Valeur"); ss.set("C1", "Commentaire")
    for row, (alias, value, comment) in enumerate(PARAMS, start=2):
        ss.set("A%d" % row, alias)
        if value is not None:
            ss.set("B%d" % row, value); ss.setAlias("B%d" % row, alias); ss.set("C%d" % row, comment)
    ss.setColumnWidth("A", 150); ss.setColumnWidth("C", 380)
    doc.recompute()
    return ss


# ---------------------------------------------------------------------------------------------
# Bois
# ---------------------------------------------------------------------------------------------
def round_corner(body, pl, name, p, side):
    """Poche « congé » sur l'arête haute gauche (side = 'G') ou droite ('D') : carré r x r moins le
    quart de cercle, traversant sur toute la profondeur. Chaque planche enlève sa part."""
    r, W, H = p["r_top"], p["larg"], p["haut"]
    s = Sk(body, "Esq_" + name, pl)
    sk = s.sk
    if side == "G":
        c, a0, a1 = (r, H - r), math.pi / 2, math.pi            # arc de (r, H) à (0, H - r)
        l1 = s.line((0, H - r), (0, H)); l2 = s.line((0, H), (r, H))
        arc = sk.addGeometry(Part.ArcOfCircle(Part.Circle(V(c[0], c[1], 0), V(0, 0, 1), r), a0, a1))
        s.c("Coincident", l1, 1, arc, 2); s.c("Coincident", l1, 2, l2, 1); s.c("Coincident", l2, 2, arc, 1)
        s.place(l1, 2, 0, H, None, "Params.haut")
    else:
        c, a0, a1 = (W - r, H - r), 0, math.pi / 2              # arc de (W, H - r) à (W - r, H)
        l1 = s.line((W, H - r), (W, H)); l2 = s.line((W, H), (W - r, H))
        arc = sk.addGeometry(Part.ArcOfCircle(Part.Circle(V(c[0], c[1], 0), V(0, 0, 1), r), a0, a1))
        s.c("Coincident", l1, 1, arc, 1); s.c("Coincident", l1, 2, l2, 1); s.c("Coincident", l2, 2, arc, 2)
        s.place(l1, 2, W, H, "Params.larg", "Params.haut")
    s.dim("Radius", (arc,), r, "Params.r_top")
    # extrémités de l'arc cotées (pas le centre : cela éviterait une tangence dégénérée au solveur)
    if side == "G":
        s.place(l1, 1, 0, H - r, None, "Params.haut - Params.r_top")
        s.place(l2, 2, r, H, "Params.r_top", "Params.haut")
    else:
        s.place(l1, 1, W, H - r, "Params.larg", "Params.haut - Params.r_top")
        s.place(l2, 2, W - r, H, "Params.larg - Params.r_top", "Params.haut")
    pocket(body, name, sk, through=True)


def build_wood(doc, p):
    """Trois planches assemblées d'onglet à 45° (trapèzes extrudés sur Dw) : le dessus, de la
    largeur hors tout à la pointe, et les deux côtés, de la hauteur hors tout ; chaque onglet va du
    coin extérieur (0 ou larg, haut) au coin intérieur (t_w ou larg - t_w, haut - t_w).
    Feuillures avant et arrière pour la façade et le dos ; arêtes du haut arrondies à cheval sur
    l'onglet (chaque planche enlève sa part). Puis la planche du bas, entre les côtés."""
    t = p["t_w"]
    W, H = p["larg"], p["haut"]
    # Bas des côtés et de la planche du bas : Z = 0, ou -t_bs si la planche descend sous les panneaux.
    bs = p.get("t_bs", 0)
    zb = "-Params.t_bs" if bs else None
    boards = {
        "Dessus": ([(0, H), (W, H), (W - t, H - t), (t, H - t)],
                   [(None, "Params.haut"), ("Params.larg", "Params.haut"), ("Params.larg - Params.t_w", "Params.haut - Params.t_w"), ("Params.t_w", "Params.haut - Params.t_w")]),
        "Cote_G": ([(0, -bs), (0, H), (t, H - t), (t, -bs)],
                   [(None, zb), (None, "Params.haut"), ("Params.t_w", "Params.haut - Params.t_w"), ("Params.t_w", zb)]),
        "Cote_D": ([(W, -bs), (W - t, -bs), (W - t, H - t), (W, H)],
                   [("Params.larg", zb), ("Params.larg - Params.t_w", zb), ("Params.larg - Params.t_w", "Params.haut - Params.t_w"), ("Params.larg", "Params.haut")]),
    }
    bodies = []
    for name, (pts, ex) in boards.items():
        body = doc.addObject("PartDesign::Body", name)
        pl = plane(body, "Plan_avant_" + name, V(0, 0, 0), 90, {})
        s = Sk(body, "Esq_" + name, pl)
        s.polygon(pts, ex)
        pad(body, "Planche_" + name, s.sk, p["Dw"], "Params.Dw", reversed_=True)
        # Feuillure avant : l'ouverture agrandie de rb, sur rec + t_d de profondeur.
        rb = p["rb"]
        s = Sk(body, "Esq_Feuillure_" + name, pl)
        s.rect2(t - rb, -bs - 1, W - t + rb, H - t + rb, "Params.t_w - Params.rb", "-Params.t_bs - 1",
                "Params.larg - Params.t_w + Params.rb", "Params.haut - Params.t_w + Params.rb")
        pocket(body, "Feuillure_" + name, s.sk, p["rec"] + p["t_d"], "Params.rec + Params.t_d")
        # Feuillure arrière, identique : le dos s'y pose comme la façade.
        pl_ar = plane(body, "Plan_arriere_" + name, V(0, p["Dw"], 0), 90, {"Base.y": "Params.Dw"})
        s = Sk(body, "Esq_Feuillure_ar_" + name, pl_ar)
        s.rect2(t - rb, -bs - 1, W - t + rb, H - t + rb, "Params.t_w - Params.rb", "-Params.t_bs - 1",
                "Params.larg - Params.t_w + Params.rb", "Params.haut - Params.t_w + Params.rb")
        pocket(body, "Feuillure_ar_" + name, s.sk, p["rec"] + p["t_d"], "Params.rec + Params.t_d", reversed_=True)
        if name in ("Dessus", "Cote_G"):      # onglets : chaque arrondi est à cheval sur le dessus et un côté
            round_corner(body, pl, "Arrondi_G_" + name, p, "G")
        if name in ("Dessus", "Cote_D"):
            round_corner(body, pl, "Arrondi_D_" + name, p, "D")
        bodies.append(body)
    # Planche du bas : entre les côtés (bout à bout, Domino), entre le dos de la façade et l'intérieur du dos.
    body = doc.addObject("PartDesign::Body", "Dessous")
    pl = vplane(body, "Plan_dessous", p["rec"] + p["t_d"], "Params.rec + Params.t_d")
    s = Sk(body, "Esq_Dessous", pl)
    bh = p.get("t_bh", 0)      # surépaisseur au-dessus de t_b : la variante l'entaille là où les pièces descendent
    s.rect2(t, -bs, W - t, p["t_b"] + bh, "Params.t_w", zb, "Params.larg - Params.t_w", "Params.t_b + Params.t_bh" if bh else "Params.t_b")
    pad(body, "Planche_Dessous", s.sk, p["Dw"] - 2 * (p["rec"] + p["t_d"]), "Params.Dw - 2 * (Params.rec + Params.t_d)", reversed_=True)
    bodies.append(body)
    return bodies


# ---------------------------------------------------------------------------------------------
# Dibond
# ---------------------------------------------------------------------------------------------
def vplane(body, name, y, ex_y):
    """Plan vertical en Y = y (normale -Y : un pad « reversed » part vers +Y)."""
    return plane(body, name, V(0, y, 0), 90, {"Base.y": ex_y})


def holes(body, sup, name, pts, d, ex_d, off=None, off_ex=None):
    s = Sk(body, "Esq_" + name, sup, off, off_ex)
    for x, z, ex_x, ex_z in pts:
        s.circle(x, z, d, ex_d, ex_x, ex_z)
    pocket(body, name, s.sk, through=True)


CORNER_X = ("Params.t_w - Params.rb / 2", "Params.larg - Params.t_w + Params.rb / 2")
CORNER_Z = ("Params.gap + Params.rb / 2", "Params.haut - Params.t_w + Params.rb / 2")
# Vis intermédiaires des deux grands côtés (haut et bas) de chaque panneau, à la hauteur des vis de
# coin : celles du haut entrent dans la planche du dessus, loin des onglets, celles du bas dans le
# chant de la planche du bas. Les vis de coin du haut sont, elles, dans le plan des onglets. Une au milieu de chaque grand côté ; ajouter des abscisses ici pour en mettre davantage.
LONG_X = ("Params.larg / 2",)


def panel_plate(doc, name, y, ex_y, p):
    """Panneau Dibond posé dans une feuillure (façade ou dos) : du bas du bois jusqu'aux feuillures
    des côtés et du dessus, trous de vis apparentes aux 4 coins et sur les deux grands côtés.
    Plan en Y = y, plaque de y à y + t_d."""
    body = doc.addObject("PartDesign::Body", name)
    pl = vplane(body, "Plan_" + name.lower(), y, ex_y)
    s = Sk(body, "Esq_" + name, pl)
    s.rect2(p["t_w"] - p["rb"] + p["gap"], p["gap"], p["larg"] - p["t_w"] + p["rb"] - p["gap"], p["haut"] - p["t_w"] + p["rb"] - p["gap"],
            "Params.t_w - Params.rb + Params.gap", "Params.gap", "Params.larg - Params.t_w + Params.rb - Params.gap",
            "Params.haut - Params.t_w + Params.rb - Params.gap")
    pad(body, "Plaque_" + name.lower(), s.sk, p["t_d"], "Params.t_d", reversed_=True)
    pts = [(eval_expr(p, ex_x), eval_expr(p, ex_z), ex_x, ex_z) for ex_x in CORNER_X + LONG_X for ex_z in CORNER_Z]
    holes(body, pl, "Vis_" + name.lower(), pts, 3.4, "3.4")
    return body, pl


def build_facade(doc, p):
    body, pl = panel_plate(doc, "Facade", p["rec"], "Params.rec", p)
    s = Sk(body, "Esq_Fenetre", pl)
    s.rounded_rect(p["win_x0"],p["win_z0"],p["win_x1"],p["win_z1"],p["win_r"],
                   "Params.win_x0","Params.win_z0","Params.win_x1","Params.win_z1","Params.win_r")
    pocket(body, "Fenetre", s.sk, through=True)
    pts = []
    for ex_x in ("Params.screw_xc - Params.screw_dx", "Params.screw_xc + Params.screw_dx"):
        for ex_z in ("Params.vis_z1", "Params.vis_z2"):
            pts.append((eval_expr(p, ex_x), eval_expr(p, ex_z), ex_x, ex_z))
    holes(body, pl, "Vis_ecran", pts, p["screw_hole"], "Params.screw_hole")
    holes(body, pl, "Grille", [(p["spk_x"], p["spk_z"], "Params.spk_x", "Params.spk_z")], p["grille_cut"], "Params.grille_cut")
    pts = []
    for sx in ("-", "+"):
        for sz in ("-", "+"):
            ex_x, ex_z = "Params.spk_x %s Params.spk_hole_r" % sx, "Params.spk_z %s Params.spk_hole_r" % sz
            pts.append((eval_expr(p, ex_x), eval_expr(p, ex_z), ex_x, ex_z))
    holes(body, pl, "Vis_HP", pts, p["spk_screw"], "Params.spk_screw")
    # Vis HP M3 à tête cylindrique : perçages cylindriques, aucun fraisage dans le Dibond.
    # Bouton marche/arrêt de panneau, au-dessus de l'écran. Plus de perçage devant le bouton bleu B1.
    holes(body, pl, "Bouton", [(p["pb_x"], p["pb_z"], "Params.pb_x", "Params.pb_z")], p["pb_hole"], "Params.pb_hole")
    return body, pl


def build_dos(doc, p):
    body, pl = panel_plate(doc, "Dos", p["y_din"], "Params.y_din", p)
    # Embase C8 + 2 vis, traversée SMA.
    s = Sk(body, "Esq_C8", pl)
    s.rect(p["c8_x"] - p["c8_cut_w"] / 2, p["c8_z"] - p["c8_cut_h"] / 2, p["c8_cut_w"], p["c8_cut_h"],
           "Params.c8_x - Params.c8_cut_w / 2", "Params.c8_z - Params.c8_cut_h / 2", "Params.c8_cut_w", "Params.c8_cut_h")
    for ex_x in ("Params.c8_x - Params.c8_pitch / 2", "Params.c8_x + Params.c8_pitch / 2"):
        s.circle(eval_expr(p, ex_x), p["c8_z"], p["c8_fix_d"], "Params.c8_fix_d", ex_x, "Params.c8_z")
    pocket(body, "Decoupe_C8", s.sk, through=True)
    holes(body, pl, "SMA", [(p["sma_x"], p["sma_z"], "Params.sma_x", "Params.sma_z")], p["sma_hole"], "Params.sma_hole")
    # Fixations M3 des modules, une esquisse par module, chaque perçage coté par des expressions de
    # Params (entraxes relevés). La fixation du PCB DAB n'est pas définie : aucun perçage pour lui.
    for name, exprs in (("Fix_IRM", IRM_HOLES), ("Fix_DCDC", DCDC_HOLES), ("Fix_ampli", AMP_HOLES)):
        holes(body, pl, name, [(eval_expr(p, ex_x), eval_expr(p, ex_z), ex_x, ex_z) for ex_x, ex_z in exprs], 3.4, "3.4")
    # ESP32 : un perçage sous chaque trou du PCB, coté depuis les bords de la carte dans Params.
    holes(body, pl, "Fix_ESP32", [(eval_expr(p, ex_x), eval_expr(p, ex_z), ex_x, ex_z) for ex_x, ex_z in ESP_HOLES], 3.4, "3.4")
    # Porte-fusible : découpe à deux plats (anti-rotation), plats horizontaux.
    s = Sk(body, "Esq_Decoupe_fusible", pl)
    s.flatted_circle(p["fuse_x"], p["fuse_z"], p["fuse_d"] + p["fuse_clear"], p["fuse_flat"] + p["fuse_clear"],
                     "Params.fuse_x", "Params.fuse_z", "Params.fuse_d + Params.fuse_clear", "Params.fuse_flat + Params.fuse_clear")
    pocket(body, "Decoupe_fusible", s.sk, through=True)
    # Évent bass-reflex : un perçage rond coté par Params. Les ouïes de ventilation sont supprimées :
    # leurs 180 mm² formaient un second évent, non accordé. L'air ne doit passer que par le tube.
    holes(body, pl, "Event", [(p["port_x"], p["port_z"], "Params.port_x", "Params.port_z")], p["port_hole"], "Params.port_hole")
    return body, pl


# Perçages du dos (X, Z) sous les fixations des modules, en expressions de Params : IRM-30 (semelle
# à 4 trous, entraxes 80 x 23), convertisseur debout (2 vis dans les encoches des pattes, à dcdc_pitch),
# ampli (4 trous aux entraxes amp_pitch_x x amp_pitch_z, motif centré sur le PCB).
IRM_HOLES = [("Params.irm_x + " + ex_x, "Params.irm_z + Params.irm30_w / 2 %s Params.irm30_hole_dy" % s)
             for ex_x in ("Params.irm30_hole_x", "Params.irm30_l - Params.irm30_hole_x") for s in "-+"]
DCDC_HOLES = [("Params.dcdc_x + Params.dcdc_w / 2", "Params.dcdc_z + Params.dcdc_l / 2 %s Params.dcdc_pitch / 2" % s) for s in "-+"]
AMP_HOLES = [("Params.amp_x + Params.amp_w / 2 %s Params.amp_pitch_x / 2" % sx, "Params.amp_z + Params.amp_d / 2 %s Params.amp_pitch_z / 2" % sz)
             for sx in "-+" for sz in "-+"]


def _xz(p, exprs):
    return [(eval_expr(p, ex_x), eval_expr(p, ex_z)) for ex_x, ex_z in exprs]


def irm_holes(p):
    return _xz(p, IRM_HOLES)


def panel_screws(p):
    """Vis de fixation d'un panneau (X, Z) : les 4 coins, puis les grands côtés."""
    return _xz(p, [(ex_x, ex_z) for ex_x in CORNER_X + LONG_X for ex_z in CORNER_Z])


# Pieds sous la planche du bas (X, Y), à foot_inset de ses quatre bords.
FOOT_XY = [(ex_x, ex_y) for ex_x in ("Params.t_w + Params.foot_inset", "Params.larg - Params.t_w - Params.foot_inset")
           for ex_y in ("Params.rec + Params.t_d + Params.foot_inset", "Params.Dw - Params.rec - Params.t_d - Params.foot_inset")]


def foot_positions(p):
    return _xz(p, FOOT_XY)


def dcdc_holes(p):
    return _xz(p, DCDC_HOLES)


# Trous de l'ESP32 dans le dos (X, Z), cotés depuis les bords du PCB : en haut à gauche, en haut à
# droite, en bas à gauche, en bas à droite, vus de l'intérieur (antenne en haut).
ESP_HOLES = [(ex_x, ex_z)
             for ex_z in ("Params.esp_z + Params.esp_w - Params.esp_hole_in", "Params.esp_z + Params.esp_hole_in")
             for ex_x in ("Params.esp_x + Params.esp_hole_in", "Params.esp_x + Params.esp_d - Params.esp_hole_in")]


def esp_holes(p):
    return [(eval_expr(p, ex_x), eval_expr(p, ex_z)) for ex_x, ex_z in ESP_HOLES]


def esp_jack_clearance(p):
    """Espace libre entre le bout des jacks de l'ESP32 (bord droit de la carte) et la joue droite."""
    return p["larg"] - p["t_w"] - (p["esp_x"] + p["esp_d"] + radio_lib.AUDIOKIT["jack_over"])


def amp_holes(p):
    return _xz(p, AMP_HOLES)


def dongle_notches(p):
    hx=(p['dongle_w']-p['dongle_pitch_x'])/2
    hz=(p['dongle_d']-p['dongle_pitch_z'])/2
    return [(p['dongle_x']+x,p['dongle_z']+z)
            for x in (hx,p['dongle_w']-hx) for z in (hz,p['dongle_d']-hz)]


def build_dab_pcb(doc, part, p):
    """Measured PCB outline, notch pitches and width. PCB thickness provisional.
    No invented connector/component placement: those still need a physical survey.
    No fixing is modelled (removed at the user's request, 06/12/2026): the bare PCB only marks
    the reserved location, dongle_gap in front of the back panel.
    """
    L,W,t,a=p['dongle_w'],p['dongle_d'],p['dongle_t'],p['dongle_gap']
    hx,hz=(L-p['dongle_pitch_x'])/2,(W-p['dongle_pitch_z'])/2
    r=p['dongle_notch']/2
    board=Part.makeBox(L,W,t,V(0,0,a))
    for x in (hx,L-hx):
        for y in (hz,W-hz):
            slot=Part.makeCylinder(r,t+2,V(x,y,a-1))
            # U-shaped openings to the two long edges, rather than closed mounting holes.
            y0=-.1 if y<W/2 else y
            slot=slot.fuse(Part.makeBox(2*r,hz+.1,t+2,V(x-r,y0,a-1)))
            board=board.cut(slot)
    feat(doc,part,'DAB_PCB',board,(.08,.34,.16))
    part.addProperty('App::PropertyString','Fidelite').Fidelite='PCB 50,5 x 17, entraxes 45,2 x 16 et encoches 2 mm relevés ; fixation non définie, emplacement réservé ; épaisseur PCB provisoire ; connectique et composants non relevés'


# ---------------------------------------------------------------------------------------------
# Composants
# ---------------------------------------------------------------------------------------------
METAL = (0.7, 0.7, 0.72)


def build_push_button(doc, part, p):
    """Bouton-poussoir de panneau Gebildet 12 mm, momentané, tête plate (Amazon B0811QKG1R).
    Repère façade : z = 0 sur la face avant, z > 0 vers l'avant. Tête devant la façade, corps fileté
    dans le perçage, écrou contre la face arrière, deux broches à souder au bout du corps.
    Le Ø12 et la tête Ø14 viennent des annonces ; les longueurs, l'écrou et les broches sont estimés."""
    d, hd, hh, L = p["pb_d"], p["pb_head_d"], p["pb_head_h"], p["pb_body"]
    inox, r_in = (0.80, 0.81, 0.83), p["pb_d"] / 2 - 1.5
    head = Part.makeCylinder(hd / 2, hh)
    try:
        head = head.makeChamfer(0.4, [e for e in head.Edges if e.BoundBox.ZMin > hh - 0.01])
    except Exception:
        pass
    body = head.fuse(Part.makeCylinder(d / 2, L, V(0, 0, -L))).removeSplitter()
    feat(doc, part, "Bouton_corps", body.cut(Part.makeCylinder(r_in, hh + 4, V(0, 0, -3))), inox)
    # Poussoir au centre de la tête, affleurant (tête plate).
    feat(doc, part, "Bouton_poussoir", Part.makeCylinder(r_in - 0.1, hh + 3, V(0, 0, -3)), (0.88, 0.89, 0.91))
    rc = p["pb_nut"] / math.sqrt(3)
    hexa = Part.Face(Part.makePolygon([V(rc * math.cos(math.radians(60 * k)), rc * math.sin(math.radians(60 * k)), 0) for k in range(7)]))
    nut = hexa.extrude(V(0, 0, p["pb_nut_h"])).cut(Part.makeCylinder(d / 2, p["pb_nut_h"] + 2, V(0, 0, -1)))
    feat(doc, part, "Bouton_ecrou", nut, inox).Placement = App.Placement(V(0, 0, -p["t_d"] - p["pb_nut_h"]), App.Rotation())
    pins = Part.makeCompound([Part.makeBox(0.5, 2, p["pb_pins"], V(sx * 2.5 - 0.25, -1, -L - p["pb_pins"])) for sx in (-1, 1)])
    feat(doc, part, "Bouton_broches", pins, (0.85, 0.7, 0.3))
    part.addProperty('App::PropertyString', 'Fidelite').Fidelite = (
        'Gebildet 12 mm inox momentané, tête plate (Amazon B0811QKG1R) : filetage Ø12 de l’annonce, tête Ø14 lue sur la version noire ; '
        'saillie de la tête, longueur du corps, écrou et broches estimés, à mesurer. Pages Amazon non ouvertes.')


def build_grille_emboutie(doc, part, p):
    """Grille métallique seule, introduite par l'arrière. Rebord retenu entre panneau et HP.
    Découpe 71 mm confirmée ; rebord, bombé, épaisseur et perforations illustratifs à mesurer.
    Le repère est au dos du rebord, avec +Z vers l'avant.
    """
    R, r = p['grille_od']/2, p['grille_cut']/2-.2
    ring = Part.makeCylinder(R,p['grille_t']).cut(Part.makeCylinder(r,3,V(0,0,-1)))
    feat(doc,part,'Grille_rebord_metal',ring,(.18,.18,.19))
    h = p['grille_dome']
    rs = (r*r+h*h)/(2*h)
    dome = Part.makeSphere(rs,V(0,0,h-rs)).common(Part.makeCylinder(r,h))
    shell = dome.cut(Part.makeSphere(rs-.6,V(0,0,h-rs)))
    # Trame indicative pour rendre visible la maille ; jamais utilisée comme plan de fabrication.
    bores=[]
    for iy in range(-11,12):
        for ix in range(-11,12):
            x,y=ix*3+(1.5 if iy%2 else 0),iy*3
            if x*x+y*y < (r-2)**2:
                bores.append(Part.makeCylinder(.8,h+2,V(x,y,-1)))
    shell=shell.cut(Part.makeCompound(bores))
    feat(doc,part,'Grille_maille_indicative',shell,(.18,.18,.19))
    part.addProperty('App::PropertyString','Fidelite').Fidelite = 'Ouverture 71 confirmée ; anneau plastique exclu ; rebord et trame à mesurer'


def build_fuse_panel(doc, part, p):
    """Porte-fusible de panneau précâblé à travers le dos : corps et écrou dedans, capuchon dehors.
    Repère du dos : z = 0 sur la face intérieure, z > 0 vers l'intérieur, le dos de -t_d à 0."""
    black = (0.08, 0.08, 0.08)
    # Canon fileté Ø fuse_d à deux plats distants de fuse_flat (relevés), plats horizontaux comme la
    # découpe ; il traverse le dos. Les plats sont prolongés sur tout le corps, faute de relevé.
    d, fl, t = p["fuse_d"], p["fuse_flat"], p["t_d"]
    canon = Part.makeCylinder(d / 2, p["fuse_body"] + t, V(0, 0, -t))
    canon = canon.common(Part.makeBox(d + 2, fl, p["fuse_body"] + t + 2, V(-d / 2 - 1, -fl / 2, -t - 1)))
    feat(doc, part, "Fusible_corps", canon, black)
    rc = p["fuse_nut"] / math.sqrt(3)
    hexa = Part.Face(Part.makePolygon([V(rc * math.cos(math.radians(60 * k)), rc * math.sin(math.radians(60 * k)), 0) for k in range(7)]))
    feat(doc, part, "Fusible_ecrou", hexa.extrude(V(0, 0, 2.5)).cut(Part.makeCylinder(d / 2, 4, V(0, 0, -1))), black)
    feat(doc, part, "Fusible_capuchon", Part.makeCylinder(p["fuse_cap_d"] / 2, p["fuse_cap"], V(0, 0, -p["t_d"] - p["fuse_cap"])), black)
    for i in range(2):
        feat(doc, part, "Fusible_fil%d" % i, Part.makeCylinder(0.9, 10, V(-2.5 + 5 * i, 0, p["fuse_body"])), (0.8, 0.1, 0.1))


def build_port(doc, part, p):
    """Évent bass-reflex Xuniu « 3-5 pouces » 35 x 80 mm, monté par l'extérieur : collerette contre la
    face extérieure du dos, tube à travers le perçage, bout libre dans le coffret.
    Repère du dos : z = 0 sur la face intérieure, z > 0 vers l'intérieur, le dos de -t_d à 0.
    Perçage, longueur, collerette et queue viennent de l'annonce ; le Ø intérieur, l'épaisseur de la
    collerette et l'arrondi de l'embouchure sont estimés. Le tube est dessiné droit, au Ø de la queue."""
    L, tf, z0 = p["port_len"], p["port_flange_t"], -p["t_d"] - p["port_flange_t"]
    tube = Part.makeCylinder(p["port_tail_d"] / 2, L, V(0, 0, z0)).fuse(Part.makeCylinder(p["port_flange_d"] / 2, tf, V(0, 0, z0)))
    tube = tube.cut(Part.makeCylinder(p["port_bore"] / 2, L + 2, V(0, 0, z0 - 1))).removeSplitter()
    try:     # embouchure extérieure arrondie, illustrative
        rim = [e for e in tube.Edges if e.BoundBox.ZMax < z0 + 0.01 and abs(e.BoundBox.XLength - p["port_bore"]) < 0.01]
        tube = tube.makeFillet(min(2.0, tf - 0.5), rim)
    except Exception:
        pass
    feat(doc, part, "Event_tube", tube, (0.06, 0.06, 0.06))
    part.addProperty('App::PropertyString', 'Fidelite').Fidelite = (
        'Xuniu « 3-5 pouces » 35 x 80 mm (Amazon B07NY1P2GY) : perçage Ø35, longueur 80, collerette Ø44 et queue Ø33 '
        'repris de l’annonce, qui admet jusqu’à 1 cm d’erreur ; Ø intérieur 30, collerette de 2,5 mm et embouchure estimés, à mesurer')


def port_clearances(p):
    """Jeux nominaux de l'évent, en mm, d'après Params (le contrôle les remesure sur les solides)."""
    r = p["port_tail_d"] / 2
    return {
        "facade": p["port_tip"] - p["rec"] - p["t_d"],                       # du bout du tube à la face intérieure de la façade
        "recouvrement_aimant": max(0.0, p["mag_back"] - p["port_tip"]),      # longueur du tube qui longe l'aimant
        "aimant": math.hypot(p["port_x"] - p["spk_x"], p["port_z"] - p["spk_z"]) - p["spk_mag"] / 2 - r,
        "planche_bas": p["port_z"] - r - p["t_b"],
        "ampli": p["port_x"] - r - p["amp_x"] - p["amp_w"],
        "alimentation": p["irm_x"] - p["port_x"] - r,
    }


def build_antenna_back(doc, part, p):
    """Antenne télescopique repliée, dressée derrière le dos. Origine : axe SMA, face extérieure du dos."""
    chrome = (0.82, 0.83, 0.86)
    feat(doc, part, "Ant_ecrou_SMA", Part.makeCylinder(4.2, 8, V(0, 6, 0), V(0, 1, 0)), chrome)
    feat(doc, part, "Ant_rotule", Part.makeCylinder(4.5, 9, V(0, 14, 0), V(0, 1, 0)).fuse(Part.makeSphere(4.5, V(0, 23, 0))), chrome)
    hgt = p["ant_fold"] - 22
    feat(doc, part, "Ant_brin", Part.makeCylinder(p["ant_d"] / 2, hgt, V(0, 23, 0)), chrome)
    feat(doc, part, "Ant_bout", Part.makeSphere(2.5, V(0, 23, hgt)), chrome)


# ---------------------------------------------------------------------------------------------
# Visserie d'assemblage : noire, têtes cylindriques à six pans creux, un seul diamètre (M3 / Ø3) sauf
# les deux vis M2,5 de l'embase C8 ; écrous hexagonaux et rondelles noirs
# ---------------------------------------------------------------------------------------------
INOX = (0.80, 0.81, 0.83)
NOIR = (0.05, 0.05, 0.06)
HEAD = "cylindrique"      # tête de toute la visserie d'assemblage (demande de l'utilisateur du 06/12/2026)
CHC = {2.5: (4.5, 2.5, 2.0), 3: (5.5, 3.0, 2.5), 4: (7.0, 4.0, 3.0)}     # d : Ø tête, hauteur, six pans (DIN 912)


def screw_shape(d, L, head="bombee"):
    """Vis d'axe Z : dessus de la tête en z = 0 (cylindrique ou bombée : tête au-dessus, de 0 à k ;
    fraisée : tête noyée sous z = 0), tige jusqu'à z = -L (longueur sous tête). Six pans creux pour
    la tête cylindrique, empreinte cruciforme pour les autres."""
    if head == "cylindrique":
        dk, k, sw = CHC.get(d, (1.8 * d, d, 0.8 * d))
        h = Part.makeCylinder(dk / 2, k)
        try:
            h = h.makeChamfer(0.1 * k, [e for e in h.Edges if e.BoundBox.ZMin > k - 0.01])
        except Exception:
            pass
        rc = sw / math.sqrt(3)
        hexa = Part.Face(Part.makePolygon([V(rc * math.cos(math.radians(60 * i)), rc * math.sin(math.radians(60 * i)), 0.45 * k) for i in range(7)]))
        return h.fuse(Part.makeCylinder(d / 2 * 0.97, L, V(0, 0, -L))).cut(hexa.extrude(V(0, 0, k)))
    if head == "fraisee":
        dk = 2 * d
        hk = (dk - d) / 2
        s = Part.makeCone(d / 2, dk / 2, hk, V(0, 0, -hk)).fuse(Part.makeCylinder(d / 2 * 0.97, L - hk, V(0, 0, -L)))
        top, dep = 0.0, 0.45 * d
    else:
        dk, k = 1.9 * d, 0.6 * d
        h = Part.makeCylinder(dk / 2, k)
        try:
            h = h.makeFillet(0.7 * k, [e for e in h.Edges if e.BoundBox.ZMin > k - 0.01])
        except Exception:
            pass
        s = h.fuse(Part.makeCylinder(d / 2 * 0.97, L, V(0, 0, -L)))
        top, dep = k, 0.5 * k
    w, ln = 0.22 * d, 0.55 * dk
    for ang in (0, 90):
        b = Part.makeBox(ln, w, dep + 1, V(-ln / 2, -w / 2, top - dep))
        b.rotate(V(0, 0, 0), V(0, 0, 1), ang)
        s = s.cut(b)
    return s


def nut_shape(d):
    """Écrou hexagonal d'axe Z, de z = 0 à z = m."""
    sf = {2.5: 5.0, 3: 5.5, 4: 7.0}.get(d, 1.75 * d)
    m = 0.8 * d
    rc = sf / math.sqrt(3)
    hexa = Part.Face(Part.makePolygon([V(rc * math.cos(math.radians(60 * k)), rc * math.sin(math.radians(60 * k)), 0) for k in range(7)]))
    return hexa.extrude(V(0, 0, m)).cut(Part.makeCylinder(d / 2, m + 2, V(0, 0, -1))), m


def add_screw(doc, part, name, d, L, head, pos, direction=V(0, 0, -1), color=NOIR):
    """Pose une vis : pos = centre de la face d'appui sous la tête ; direction = sens de vissage."""
    o = feat(doc, part, name, screw_shape(d, L, head), color)
    o.addProperty('App::PropertyString','TypeTete','Radio').TypeTete=head
    o.addProperty('App::PropertyFloat','Diametre','Radio').Diametre=d
    o.Placement = App.Placement(pos, App.Rotation(V(0, 0, -1), direction))
    return o


def add_nut(doc, part, name, d, pos, direction=V(0, 0, 1)):
    """Écrou : pos = centre de sa face d'appui, direction = vers l'extérieur de la face d'appui."""
    shape, m = nut_shape(d)
    o = feat(doc, part, name, shape, NOIR)
    o.Placement = App.Placement(pos, App.Rotation(V(0, 0, 1), direction))
    return o


def add_washer(doc, part, name, d, pos, direction=V(0, 0, 1)):
    """Rondelle plate : pos = centre de sa face d'appui, direction = vers l'extérieur de cette face.
    Renvoie son épaisseur."""
    od, s = {2.5: 6.0, 3: 7.0, 4: 9.0}.get(d, 2.3 * d), 0.5
    ring = Part.makeCylinder(od / 2, s).cut(Part.makeCylinder(d / 2 + 0.1, s + 2, V(0, 0, -1)))
    o = feat(doc, part, name, ring, NOIR)
    o.Placement = App.Placement(pos, App.Rotation(V(0, 0, 1), direction))
    return s


def build_visserie(doc, g, p):
    """Vis du dos (chants du bois), de la C8 et des modules fixés sur le dos (repère global :
    têtes sur la face extérieure du dos, écrous ou entretoises à l'intérieur)."""
    vis = container(doc, None, "Visserie", at(0, 0, 0), {})
    g.addObject(vis)
    Yin, Yout = V(0, -1, 0), V(0, 1, 0)
    out, Dw = p["y_dout"], p["y_din"]     # faces extérieure et intérieure du dos
    # 6 vis à bois Ø3 x panel_screw comme la façade : 4 aux coins, 1 au milieu de chaque grand côté.
    for i, ex_x in enumerate(CORNER_X):
        for j, ex_z in enumerate(CORNER_Z):
            add_screw(doc, vis, "Vis_coin_dos%d%d" % (i, j), 3, p["panel_screw"], HEAD, V(eval_expr(p, ex_x), out, eval_expr(p, ex_z)), Yin)
    for i, ex_x in enumerate(LONG_X):
        for j, ex_z in enumerate(CORNER_Z):
            add_screw(doc, vis, "Vis_long_dos%d%d" % (i, j), 3, p["panel_screw"], HEAD, V(eval_expr(p, ex_x), out, eval_expr(p, ex_z)), Yin)
    for i, sx in enumerate((-1, 1)):
        x = p["c8_x"] + sx * p["c8_pitch"] / 2
        # Trous de la bride Ø2,5 (relevé) : M2,5 x 10, écrou à l'intérieur.
        add_screw(doc, vis, "Vis_C8_%d" % i, 2.5, 10, HEAD, V(x, out + 2, p["c8_z"]), Yin)
        add_nut(doc, vis, "Ecrou_C8_%d" % i, 2.5, V(x, Dw, p["c8_z"]), Yin)
    # IRM-30 et convertisseur : M3 depuis l'extérieur, écrous sur leurs pattes. Semelle de l'IRM (2 mm) contre le dos.
    for i, (x, z) in enumerate(irm_holes(p)):
        add_screw(doc, vis, "Vis_IRM%d" % i, 3, 8, HEAD, V(x, out, z), Yin)
        add_nut(doc, vis, "Ecrou_IRM%d" % i, 3, V(x, Dw - 2, z), Yin)
    # Encoches du convertisseur larges de 4 mm : rondelle Ø7 sous l'écrou M3 pour porter sur la patte.
    for i, (x, z) in enumerate(dcdc_holes(p)):
        add_screw(doc, vis, "Vis_DCDC%d" % i, 3, 8, HEAD, V(x, out, z), Yin)
        s = add_washer(doc, vis, "Rondelle_DCDC%d" % i, 3, V(x, Dw - p["dcdc_ear_t"], z), Yin)
        add_nut(doc, vis, "Ecrou_DCDC%d" % i, 3, V(x, Dw - p["dcdc_ear_t"] - s, z), Yin)
    # ESP32 et ampli : vis M3 depuis l'extérieur dans les entretoises, avec 3 mm de filet en prise au
    # moins, longueur arrondie au millimètre (M3 x 5 pour des panneaux de 1,6 mm). Côté PCB, M3 x 5 si
    # les deux vis gardent 0,5 mm entre elles dans l'entretoise, sinon M3 x 4.
    ld = math.ceil(p["t_d"] + 3)
    for name, pts, so, t in (("ESP", esp_holes(p), p["esp_standoff"], p["esp_t"]), ("AMP", amp_holes(p), p["amp_so"], 1.6)):
        lp = 5 if (ld - p["t_d"]) + (5 - t) <= so - 0.5 else 4
        for i, (x, z) in enumerate(pts):
            add_screw(doc, vis, "Vis_%s_dos%d" % (name, i), 3, ld, HEAD, V(x, out, z), Yin)
            add_screw(doc, vis, "Vis_%s_pcb%d" % (name, i), 3, lp, HEAD, V(x, Dw - so - t, z), Yout)
    return vis


def foot_shape(p):
    """Pied conique en caoutchouc : grand Ø contre le boîtier (z = 0), petit Ø au sol (z = -foot_h),
    passage de vis Ø3,2 et logement de tête Ø7 ouvert vers le sol ; il reste foot_seat de matière
    (caoutchouc et rondelle noyée) sous la tête. Cotes extérieures de l'annonce, logement estimé."""
    h = p["foot_h"]
    s = Part.makeCone(p["foot_d2"] / 2, p["foot_d"] / 2, h, V(0, 0, -h))
    s = s.cut(Part.makeCylinder(1.6, h + 2, V(0, 0, -h - 1)))
    return s.cut(Part.makeCylinder(3.5, h - p["foot_seat"] + 1, V(0, 0, -h - 1)))


def build_feet(doc, g, p):
    """Quatre pieds vissés sous la planche du bas, de bas en haut, avec les vis Ø3 x foot_screw
    fournies. Positions liées à Params (FOOT_XY)."""
    pieds = container(doc, None, "Pieds", at(0, 0, 0), {})
    g.addObject(pieds)
    for i, (ex_x, ex_y) in enumerate(FOOT_XY):
        x, y = eval_expr(p, ex_x), eval_expr(p, ex_y)
        o = feat(doc, pieds, "Pied%d" % i, foot_shape(p), (0.07, 0.07, 0.07))
        bs = p.get("t_bs", 0)      # pieds sous la planche du bas, qui descend de t_bs sous Z = 0
        o.Placement = App.Placement(V(x, y, -bs), App.Rotation())
        v = add_screw(doc, pieds, "Vis_pied%d" % i, 3, p["foot_screw"], "bombee", V(x, y, -p["foot_seat"] - bs), V(0, 0, 1), INOX)
        for obj in (o, v):
            obj.setExpression(".Placement.Base.x", ex_x)
            obj.setExpression(".Placement.Base.y", ex_y)
        if bs:
            o.setExpression(".Placement.Base.z", "-Params.t_bs")
    pieds.addProperty('App::PropertyString', 'Fidelite').Fidelite = (
        'sourcing map 15 x 12 x 8 mm (Amazon B09NKV9DC9) : Ø15, Ø12 et hauteur 8 repris de l’annonce, page non ouverte ; '
        'logement de la tête et épaisseur sous la tête estimés, à mesurer')
    return pieds


def trim_glass_corners(doc, p):
    """Recoupe les coins du verre de la carte importée au rayon relevé (glass_r) : le STEP les dessine
    à 4,25 mm, plus pointus que le verre réel, et ils entreraient dans la découpe de la façade.
    Repère de la carte importée : x et z dans le plan du PCB, y vers l'arrière, face avant du PCB
    principal en y = 0, face du verre en y = -glass_to_pcb. Seule l'épaisseur du verre est touchée."""
    T = p["glass_h"] + 1.0
    y_back = -(p["glass_to_pcb"] - p["glass_h"]) - 0.02      # juste devant le PCB de l'écran
    x0, z0 = p["glass_x0"], p["glass_z0"]
    W, H = p["glass_x1"] - p["glass_x0"], p["glass_z1"] - p["glass_z0"]
    keep = rounded_box(W, H, T, p["glass_r"])               # profil du verre relevé, coins arrondis
    keep.rotate(V(0, 0, 0), V(1, 0, 0), 90)                  # profil dans le plan x-z, épaisseur vers -y
    keep.translate(V(x0, y_back, z0))
    tool = Part.makeBox(W + 4, T, H + 4, V(x0 - 2, y_back - T, z0 - 2)).cut(keep)
    for o in doc.Objects:
        if o.TypeId == "Part::Feature" and o.Label.startswith("MB1166"):
            color = getattr(o, "Couleur", None)
            o.Shape = o.Shape.cut(tool)
            if color is not None:
                o.Couleur = color


def build_components(doc, p):
    g = doc.addObject("App::DocumentObjectGroup", "Composants")
    # Repère façade : x = X, y = Z, z = vers l'avant (-Y), origine sur la face avant de la façade.
    fac = container(doc, None, "Repere_facade", at(0, 0, 0, V(1, 0, 0), 90), {"Base.y": "Params.rec"})
    g.addObject(fac)
    rot = container(doc, fac, "Disco", at(0, 0, 0), {"Base.x": "Params.x_c", "Base.y": "Params.z_c", "Rotation.Angle": "Params.disco_rot"})
    disco = container(doc, rot, "Disco_carte", at(0, 0, 0, V(1, 0, 0), -90), {"Base.z": "-Params.glass_to_pcb"})
    step = os.path.join(HERE, DISCO_STEP)
    if os.path.exists(step):
        import Import
        before = set(doc.Objects)
        Import.insert(step, doc.Name)
        new = set(doc.Objects) - before
        for o in new:
            if not o.InList:
                disco.addObject(o)
        for o in list(new):
            if o.TypeId == "Part::Feature" and o.Label.startswith("Vis"):
                doc.removeObject(o.Name)
            elif o.TypeId == "Part::Feature":
                for key, col in (("MB1248", (0.10, 0.35, 0.15)), ("MB1166", (0.12, 0.12, 0.14)), ("Entretoise", (0.8, 0.7, 0.3))):
                    if o.Label.startswith(key):
                        o.addProperty("App::PropertyColor", "Couleur", "Radio").Couleur = col
        labels = [o.Label for o in doc.Objects if o.TypeId == 'Part::Feature']
        if not all(any(s.startswith(k) for s in labels) for k in ('MB1248', 'MB1166')):
            raise ValueError('Import Discovery incomplet : les deux cartes sont requises')
        trim_glass_corners(doc, p)
        rot.addProperty('App::PropertyString', 'SourceSHA256').SourceSHA256 = hashlib.sha256(open(step, 'rb').read()).hexdigest()
        rot.addProperty('App::PropertyString', 'Fidelite').Fidelite = ('Source SolidWorks simplifiée : enveloppes, sans implantation exhaustive des composants ; révision matérielle à confirmer ; '
                                                                       'coins du verre recoupés au rayon relevé (glass_r), le verre source restant 0,24 mm moins large que le verre relevé')
    else:
        raise FileNotFoundError("Modèle Discovery requis : " + step + "; aucune substitution simplifiée automatique")
    # Vis d'écran M3 x 12 à tête cylindrique, au même diamètre que le reste (l'utilisateur modifie le
    # montage de la carte pour cela), et cales de 0,6 mm entre la façade et le PCB écran. Repère façade : z = 0 sur la face avant, z < 0 vers l'intérieur.
    vfa = container(doc, fac, "Visserie_facade", at(0, 0, 0), {})
    cales = container(doc, fac, "Cales_ecran", at(0, 0, 0), {})
    for i, ex_x in enumerate(("Params.screw_xc - Params.screw_dx", "Params.screw_xc + Params.screw_dx")):
        for j, ex_z in enumerate(("Params.vis_z1", "Params.vis_z2")):
            k = 2 * i + j
            x, z = eval_expr(p, ex_x), eval_expr(p, ex_z)
            add_screw(doc, vfa, "Vis_ecran%d" % k, 3, 12, HEAD, V(x, z, 0))
            ring = Part.makeCylinder(p["cale_d"] / 2, p["glass_h"] - p["t_d"]).cut(Part.makeCylinder(p["screw_hole"] / 2, 2, V(0, 0, -0.5)))
            o = feat(doc, cales, "Cale%d" % k, ring, (0.9, 0.9, 0.85))
            o.Placement = App.Placement(V(x, z, -p["glass_h"]), App.Rotation())
    # 6 vis à bois Ø3 x panel_screw dans les épaulements de la feuillure : 4 aux coins (dans le plan de l'onglet
    # en haut, dans les côtés en bas), 1 au milieu de chaque grand côté (dessus et chant de la planche du bas).
    for i, ex_x in enumerate(CORNER_X):
        for j, ex_z in enumerate(CORNER_Z):
            add_screw(doc, vfa, "Vis_coin%d%d" % (i, j), 3, p["panel_screw"], HEAD, V(eval_expr(p, ex_x), eval_expr(p, ex_z), 0))
    for i, ex_x in enumerate(LONG_X):
        for j, ex_z in enumerate(CORNER_Z):
            add_screw(doc, vfa, "Vis_long%d%d" % (i, j), 3, p["panel_screw"], HEAD, V(eval_expr(p, ex_x), eval_expr(p, ex_z), 0))
    # Grille métallique seule derrière la façade, rebord intercalé devant le joint du HP.
    # Quatre vis M3 x 16 à tête cylindrique visibles ; derrière le cadre du HP, une rondelle Ø7 sur
    # chaque lumière (4,5 mm de large, prévue pour du M4) puis l'écrou M3.
    hp = container(doc, fac, "HP", at(0, 0, 0), {"Base.x": "Params.spk_x", "Base.y": "Params.spk_z", "Base.z": "-Params.t_d - Params.grille_t"})
    build_speaker(doc, hp, p)
    gr = container(doc, fac, "Grille_HP", at(0, 0, 0), {"Base.x": "Params.spk_x", "Base.y": "Params.spk_z", "Base.z": "-Params.t_d - Params.grille_t"})
    build_grille_emboutie(doc, gr, p)
    rh = p["spk_hole_r"]
    for i, (sx, sy) in enumerate(((-1, -1), (-1, 1), (1, -1), (1, 1))):
        x, z = p["spk_x"] + sx * rh, p["spk_z"] + sy * rh
        add_screw(doc, vfa, "Vis_HP%d" % i, 3, 16, HEAD, V(x, z, 0))
        zf = -(p["t_d"] + p["grille_t"] + p["spk_flange"])
        w = add_washer(doc, vfa, "Rondelle_HP%d" % i, 3, V(x, z, zf), V(0, 0, -1))
        add_nut(doc, vfa, "Ecrou_HP%d" % i, 3, V(x, z, zf - w), V(0, 0, -1))
    # Bouton marche/arrêt de panneau, au-dessus de l'écran (choix de l'utilisateur du 06/12/2026) : il
    # remplace la rallonge imprimée sur le bouton bleu B1. Deux fils le relient aux bornes de B1.
    btn = container(doc, fac, "Bouton_facade", at(0, 0, 0), {"Base.x": "Params.pb_x", "Base.y": "Params.pb_z"})
    build_push_button(doc, btn, p)

    # Dos : repère x = X, y = Z, z = vers l'intérieur (-Y), origine sur la face intérieure du dos.
    dos = container(doc, None, "Repere_dos", at(0, 0, 0, V(1, 0, 0), 90), {"Base.y": "Params.y_din"})
    g.addObject(dos)
    # Demande de l'utilisateur (06/12/2026) : ni doublure ni cales, chaque module est fixé directement
    # au dos et aucun n'en recouvre un autre. La semelle de l'IRM porte sur le Dibond.
    irm = container(doc, dos, "IRM_30_12ST", at(0, 0, 0), {"Base.x": "Params.irm_x", "Base.y": "Params.irm_z"})
    build_irm30(doc, irm, p)
    # Convertisseur debout : sa longueur suit Z, les fils 12 V en bas (vers l'IRM), le 5 V en haut.
    dc = container(doc, dos, "DCDC_12_5V", at(0, 0, 0, V(0, 0, 1), 90), {"Base.x": "Params.dcdc_x + Params.dcdc_w", "Base.y": "Params.dcdc_z"})
    build_dcdc(doc, dc, p)
    esp = container(doc, dos, "ESP32_Audio_Kit", at(0, 0, 0, V(0, 0, 1), -90), {"Base.x": "Params.esp_x", "Base.y": "Params.esp_top"})
    build_esp32(doc, esp, p)
    amp = container(doc, dos, "Ampli_TPA3118", at(0, 0, 0), {"Base.x": "Params.amp_x", "Base.y": "Params.amp_z", "Base.z": "Params.amp_so"})
    build_ampli(doc, amp, p)
    so = container(doc, dos, "Entretoises_ampli", at(0, 0, 0), {})
    for i, (x, z) in enumerate(amp_holes(p)):
        feat(doc, so, "Entretoise_ampli%d" % i, Part.makeCylinder(2.5, p["amp_so"], V(x, z, 0)).cut(Part.makeCylinder(1.25, p["amp_so"] + 2, V(x, z, -1))), (0.85, 0.8, 0.4))
    dg = container(doc, dos, "DAB_PCB_nu", at(0, 0, 0), {"Base.x": "Params.dongle_x", "Base.y": "Params.dongle_z"})
    build_dab_pcb(doc,dg,p)
    fz = container(doc, dos, "Porte_fusible", at(0, 0, 0), {"Base.x": "Params.fuse_x", "Base.y": "Params.fuse_z"})
    build_fuse_panel(doc, fz, p)
    ev = container(doc, dos, "Event_bass_reflex", at(0, 0, 0), {"Base.x": "Params.port_x", "Base.y": "Params.port_z"})
    build_port(doc, ev, p)

    # Au dos : C8 (bride dehors, corps dans la découpe, cosses dedans), traversée SMA + câble, antenne.
    # Repère de l'embase : axe de la prise sur la face extérieure du dos, bride de 0 à +2 en Y.
    c8 = container(doc, None, "Embase_C8", at(0, 0, 0), {"Base.x": "Params.c8_x", "Base.y": "Params.y_dout", "Base.z": "Params.c8_z"})
    g.addObject(c8)
    black = (0.1, 0.1, 0.1)
    bw, bh = p["c8_body_w"], p["c8_body_h"]
    bride = Part.makeBox(bw, 2, bh, V(-bw / 2, 0, -bh / 2))
    for sx in (-1, 1):     # 2 trous Ø2,5 à l'entraxe 28, relevés
        bride = bride.cut(Part.makeCylinder(p["c8_hole"] / 2, 4, V(sx * p["c8_pitch"] / 2, -1, 0), V(0, 1, 0)))
    feat(doc, c8, "C8_bride", bride, black)
    cw, ch, cl = p["c8_cut_w"] - 0.6, p["c8_cut_h"] - 0.6, p["c8_body_in"] + p["t_d"]
    feat(doc, c8, "C8_corps", Part.makeBox(cw, cl, ch, V(-cw / 2, -cl, -ch / 2)), black)
    sma = container(doc, None, "SMA_antenne", at(0, 0, 0, V(1, 0, 0), -90), {"Base.x": "Params.sma_x", "Base.y": "Params.y_dout", "Base.z": "Params.sma_z"})
    g.addObject(sma)
    gold = (0.85, 0.7, 0.3)
    o = prim(doc, sma, "Cylinder", "SMA_corps", at(0, 0, 0), gold, Radius=3.2, Height="Params.sma_barrel")
    o.setExpression(".Placement.Base.z", "-(Params.sma_barrel - 6)")
    prim(doc, sma, "Prism", "SMA_ecrou_ext", at(0, 0, 0), gold, Polygon=6, Circumradius=4.6, Height=2)
    o = prim(doc, sma, "Prism", "SMA_ecrou_int", at(0, 0, 0), gold, Polygon=6, Circumradius=4.6, Height=2)
    o.setExpression(".Placement.Base.z", "-Params.t_d - 2")
    cab = container(doc, None, "Cable_SMB", at(0, 0, 0, V(1, 0, 0), -90), {"Base.x": "Params.sma_x", "Base.y": "Params.y_dout", "Base.z": "Params.sma_z"})
    g.addObject(cab)
    o = prim(doc, cab, "Prism", "Cable_ecrou_SMA", at(0, 0, 0), gold, Polygon=6, Circumradius=4.6, Height=7)
    o.setExpression(".Placement.Base.z", "-(Params.sma_barrel - 6) - 7")
    o = prim(doc, cab, "Cylinder", "Cable_manchon", at(0, 0, 0), black, Radius=2.6, Height=6)
    o.setExpression(".Placement.Base.z", "-(Params.sma_barrel - 6) - 13")
    ant = container(doc, None, "Antenne_telescopique", at(0, 0, 0), {"Base.x": "Params.sma_x", "Base.y": "Params.y_dout", "Base.z": "Params.sma_z"})
    g.addObject(ant)
    build_antenna_back(doc, ant, p)
    build_visserie(doc, g, p)
    build_feet(doc, g, p)
    return g


# ---------------------------------------------------------------------------------------------
# Contrôles, exports
# ---------------------------------------------------------------------------------------------
def check(bodies, comps):
    msgs = []
    cross = ("SMA_antenne", "Embase_C8", "Visserie", "Visserie_facade", "Porte_fusible", "Pieds")
    for name, (s, _, key) in comps.items():
        if key in cross:
            continue
        for body in bodies:
            v = s.common(body.Shape).Volume
            if v > 0.5:
                msgs.append("COLLISION %s / %s : %.0f mm3" % (name, body.Name, v))
    items = [(n, v) for n, v in comps.items() if v[2] not in ("Visserie", "Visserie_facade")]
    for i, (n1, (s1, _, k1)) in enumerate(items):
        for n2, (s2, _, k2) in items[i + 1:]:
            if k1 != k2 and s1.BoundBox.intersect(s2.BoundBox):
                v = s1.common(s2).Volume
                if v > 0.5:
                    msgs.append("COLLISION %s / %s : %.0f mm3" % (n1, n2, v))
    for i, b1 in enumerate(bodies):
        for b2 in bodies[i + 1:]:
            if b1.Shape.BoundBox.intersect(b2.Shape.BoundBox):
                v = b1.Shape.common(b2.Shape).Volume
                if v > 0.5:
                    msgs.append("COLLISION %s / %s : %.0f mm3" % (b1.Name, b2.Name, v))
    return msgs


def walk_solids(group):
    """Solides des composants en repère global ; clé = conteneur de premier niveau (les repères
    façade et dos ne servent pas de clé)."""
    out = {}

    def walk(o, key):
        if o.TypeId in ("App::Part", "App::DocumentObjectGroup"):
            for c in o.Group:
                walk(c, key or (None if o.Name in ("Composants", "Repere_facade", "Repere_dos") else o.Name))
        elif hasattr(o, "Shape") and not o.Shape.isNull() and o.Shape.Volume > 0:
            s = o.Shape.copy()
            s.Placement = o.getGlobalPlacement()
            out[o.Name] = (s, tuple(getattr(o, "Couleur", (0.5, 0.5, 0.5))[:3]), key or o.Name)
    walk(group, None)
    return out


def export(doc, p, bodies):
    import Import
    d = out_dir()
    doc.saveAs(os.path.join(d, "radio_reveil_tuner.FCStd"))
    # Export explicit global placements, independent of the importer/exporter preferences.
    flat = App.newDocument('ExportTuner')
    parts = []
    for name, (shape, color, _) in walk_solids(doc.getObject('Composants')).items():
        o = flat.addObject('Part::Feature', name)
        o.Shape = shape
        if o.ViewObject:
            o.ViewObject.ShapeColor = color
        parts.append(o)
    for b in bodies:
        o = flat.addObject('Part::Feature', b.Name)
        o.Shape = b.Shape
        parts.append(o)
    flat.recompute()
    Import.export(parts, os.path.join(d, "radio_reveil_tuner.step"))
    App.closeDocument(flat.Name)
    B = {b.Name: b for b in bodies}
    panels = [("facade", B["Facade"], doc.getObject("Plan_facade")),
              ("dos", B["Dos"], doc.getObject("Plan_dos"))]
    write_dxf(os.path.join(d, "dibond_tuner.dxf"), [face_outline(b, pl) for _, b, pl in panels], p["larg"] + 40, [n for n, _, _ in panels])


def debit(p):
    """Fiche de débit du bois."""
    W, H, Dw, t, tb = p["larg"], p["haut"], p["Dw"], p["t_w"], p["t_b"]
    return [
        "Débit bois :",
        "  dessus : 1 x %.1f mm à la pointe (épaisseur %.0f, largeur %.0f), onglets à 45° aux deux bouts" % (W, t, Dw),
        "  côtés : 2 x %.1f mm à la pointe (épaisseur %.0f, largeur %.0f), onglet à 45° en haut, coupe d'équerre en bas" % (H + p.get("t_bs", 0), t, Dw),
        "  dessous (caché) : 1 x %.1f mm (épaisseur %.0f, largeur %.0f), entre les côtés" % (W - 2 * t, tb + p.get("t_bs", 0) + p.get("t_bh", 0), Dw - 2 * (p["rec"] + p["t_d"])),
        "  feuillures avant et arrière %g x %g mm à l'intérieur des côtés et du dessus ; arrondi r %.0f sur les 2 arêtes du haut, à cheval sur l'onglet"
        % (p["rb"], p["rec"] + p["t_d"], p["r_top"]),
    ]


def build():
    if DOC_NAME in App.listDocuments():
        App.closeDocument(DOC_NAME)
    doc = App.newDocument(DOC_NAME)
    ss = make_params(doc)
    p = {alias: float(ss.get(alias)) for alias, value, _ in PARAMS if value is not None}
    wood = build_wood(doc, p)
    facade, _ = build_facade(doc, p)
    dos, _ = build_dos(doc, p)
    build_components(doc, p)
    doc.recompute()
    bodies = wood + [facade, dos]
    bad = [o.Name for o in doc.Objects if "Invalid" in o.State or "Error" in o.State]
    comps = walk_solids(doc.getObject("Composants"))
    report = [
        "Boîtier : L %.1f x P %.0f x H %.0f mm (bois %.0f, panneaux %g) ; volume ≈ %.1f L"
        % (p["larg"], p["prof"], p["haut"], p["t_w"], p["t_d"], p["larg"] * p["prof"] * p["haut"] / 1e6),
        "Écran : centre X %.1f, Z %.1f ; HP : X %.1f, Z %.1f ; bois visible %.0f mm (côtés et dessus), façade jusqu'en bas"
        % (p["win_xc"], p["win_z"], p["spk_x"], p["spk_z"], p["t_w"] - p["rb"]),
        "Marges : grille / bois du dessus %.1f mm ; vis d'écran droite / bois %.1f mm"
        % (p["haut"] - p["t_w"] + p["rb"] - p["spk_z"] - p["grille_od"] / 2,
           p["larg"] - p["t_w"] + p["rb"] - (p["screw_xc"] + p["screw_dx"] + 4)),
        "Bouton marche/arrêt : Gebildet 12 mm momentané, perçage Ø%.1f de la façade en X %.1f, Z %.2f ; tête Ø%.0f à %.1f mm du verre "
        "et du bois du dessus ; %.0f mm derrière la façade, broches comprises ; plus de perçage devant le bouton bleu B1 (X %.1f, Z %.1f)"
        % (p["pb_hole"], p["pb_x"], p["pb_z"], p["pb_head_d"], p["pb_z"] - p["win_z1"] - p["pb_head_d"] / 2,
           p["pb_body"] + p["pb_pins"] - p["t_d"], p["btn_x"], p["btn_z"]),
        "Dos : modules fixés directement, sans doublure ni cales, aucun ne recouvre l'autre ; IRM horizontal en bas, C8 à Z %.1f ; "
        "DAB / ampli %.1f mm ; ESP32 %.1f mm au-dessus de l'IRM, sur entretoises de %.0f mm ; convertisseur debout, %.1f mm à gauche de l'ESP32"
        % (p['c8_z'], p['dongle_z'] - p['amp_z'] - p['amp_d'], p['esp_z'] - p['irm_z'] - p['irm30_w'], p['esp_standoff'],
           p['esp_x'] - p['dcdc_x'] - p['dcdc_w']),
        "ESP32 (relevé MAPA) : PCB X %.1f à %.1f, Z %.1f à %.1f ; perçages Ø3,4 du dos en X %.1f et %.1f, Z %.1f et %.1f ; "
        "jacks à %.1f mm de la joue droite, micro-USB tournés vers la gauche"
        % ((p['esp_x'], p['esp_x'] + p['esp_d'], p['esp_z'], p['esp_z'] + p['esp_w'])
           + tuple(sorted({x for x, _ in esp_holes(p)})) + tuple(sorted({z for _, z in esp_holes(p)}))
           + (esp_jack_clearance(p),)),
        "Perçages du dos (relevés du 06/12/2026) : IRM-30 Ø3,4 en X %.1f et %.1f, Z %.2f et %.2f ; convertisseur Ø3,4 en X %.1f, Z %.3f et %.3f "
        "(entraxe %.2f dans les encoches de %.1f à %.1f) ; ampli Ø3,4 en X %.1f et %.1f, Z %.1f et %.1f ; "
        "C8 Ø%.1f en X %.1f et %.1f, Z %.1f ; porte-fusible Ø%.1f à deux plats de %.1f en X %.1f, Z %.1f"
        % (tuple(sorted({x for x, _ in irm_holes(p)})) + tuple(sorted({z for _, z in irm_holes(p)}))
           + (dcdc_holes(p)[0][0],) + tuple(sorted({z for _, z in dcdc_holes(p)})) + (p['dcdc_pitch'], p['dcdc_pitch_min'], p['dcdc_pitch_max'])
           + tuple(sorted({x for x, _ in amp_holes(p)})) + tuple(sorted({z for _, z in amp_holes(p)}))
           + (p['c8_fix_d'], p['c8_x'] - p['c8_pitch'] / 2, p['c8_x'] + p['c8_pitch'] / 2, p['c8_z'],
              p['fuse_d'] + p['fuse_clear'], p['fuse_flat'] + p['fuse_clear'], p['fuse_x'], p['fuse_z'])),
        "Volume intérieur géométrique avant composants : %.3f L (charge bass-reflex : sans ouïes, l'air ne passe que par l'évent ; joints des panneaux à prévoir)"
        % ((p['larg']-2*p['t_w'])*(p['haut']-p['t_w']-p['t_b'])*(p['Dw']-2*(p['rec']+p['t_d']))/1e6),
        "Évent Xuniu 35 x 80 : perçage Ø%.0f du dos en X %.1f, Z %.1f ; tube Ø%.0f, bout à %.1f mm de la façade ; jeux : aimant du HP %.1f mm "
        "(sur %.1f mm de long), planche du bas %.1f mm, ampli %.1f mm, alimentation %.1f mm"
        % ((p['port_hole'], p['port_x'], p['port_z'], p['port_tail_d'])
           + tuple(port_clearances(p)[k] for k in ('facade', 'aimant', 'recouvrement_aimant', 'planche_bas', 'ampli', 'alimentation'))),
        "Panneaux : %d vis à bois Ø3 x %.0f chacun (%g mm dans le bois), en X %s et Z %s ; onglets à 45° du dessus et des côtés, du coin extérieur (Z %.1f) au coin intérieur (Z %.1f), vis de coin du haut dans leur plan ; joints en X %.1f et %.1f (côtés / planche du bas)"
        % (len(panel_screws(p)), p["panel_screw"], p["panel_screw"] - p["t_d"], " / ".join("%.2f" % x for x in sorted({x for x, _ in panel_screws(p)})),
           " / ".join("%.1f" % z for z in sorted({z for _, z in panel_screws(p)})), p['haut'], p['haut'] - p['t_w'], p['t_w'], p['larg'] - p['t_w']),
        "Pieds Ø%.0f x %.0f sous la planche du bas, axes en X %s et Y %s ; vis Ø3 x %.0f, %.1f mm dans le bois de %.0f mm ; hauteur hors tout avec les pieds %.0f mm"
        % (p['foot_d'], p['foot_h'], " / ".join("%.1f" % x for x in sorted({x for x, _ in foot_positions(p)})),
           " / ".join("%.1f" % y for y in sorted({y for _, y in foot_positions(p)})), p['foot_screw'], p['foot_screw'] - p['foot_seat'], p['t_b'],
           p['haut'] + p['foot_h']),
    ] + debit(p)
    report += ["ERREUR de recalcul : " + ", ".join(bad)] if bad else []
    report += check(bodies, comps) or ["Aucune collision détectée"]
    low = [n for n, (sh, _, k) in comps.items() if k in ("Visserie", "Visserie_facade") and sh.BoundBox.ZMin < -0.01]
    report += ["VIS QUI DÉPASSENT DESSOUS : " + ", ".join(low)] if low else ["Aucune vis ne dépasse sous le boîtier"]
    return doc, p, bodies, comps, report


def main():
    doc, p, bodies, comps, report = build()
    for line in report:
        print(line, flush=True)
    with open(os.path.join(out_dir(), 'controle_mecanique.json'), 'w') as f:
        json.dump({'dimensions_mm': {k: p[k] for k in ('larg', 'prof', 'haut')},
                   'report': report, 'discovery_source_sha256': doc.getObject('Disco').SourceSHA256,
                   'limites': ['CAO partielle des cartes, références à confirmer',
                               'Vérification géométrique uniquement ; isolation secteur et CEM non certifiées']}, f, indent=2, ensure_ascii=False)
    if App.GuiUp:
        import FreeCADGui as Gui
        radio_lib.style_document(doc)
        doc.saveAs(os.path.join(out_dir(), "radio_reveil_tuner.FCStd"))
        Gui.activeDocument().activeView().viewIsometric()
        Gui.SendMsgToActiveView("ViewFit")
    else:
        export(doc, p, bodies)


if __name__ == "__main__":
    main()
