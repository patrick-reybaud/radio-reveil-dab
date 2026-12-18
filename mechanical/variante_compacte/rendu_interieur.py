# -*- coding: utf-8 -*-
"""
Vue réaliste du « Tuner 1975 » (version basse) posé sur un plan de travail, dans une cuisine ou un
bureau : scène Blender entièrement procédurale (aucune texture téléchargée), rendu Cycles.

Entrées : pieces.npz / pieces.json écrits par export_rendu.py (pièces visibles du modèle FreeCAD, en
mètres) et une capture de l'interface (sim/screenshots/radio.png) affichée sur l'écran.

Lancement, depuis la racine du dépôt :
  LANG=fr_FR.UTF-8 /Applications/FreeCAD.app/Contents/Resources/bin/python \
      mechanical/variante_compacte/export_rendu.py /tmp/rendu_export
  blender -b -P mechanical/variante_compacte/rendu_interieur.py -- \
      --export /tmp/rendu_export --out mechanical/variante_compacte/compact_rendu_interieur.png
Options : --ecran <png> (capture de l'interface), --samples N, --res LxH, --blend <fichier .blend à garder>.
"""
import json
import math
import os
import tempfile
import sys

import bpy
import numpy as np
from mathutils import Vector

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))


def args():
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    opt = {"export": os.path.join(tempfile.gettempdir(), "tuner1975_rendu_export"), "out": os.path.join(HERE, "compact_rendu_interieur.png"),
           "ecran": os.path.join(ROOT, "sim", "screenshots", "radio.png"), "samples": "256", "res": "1920x1200", "blend": ""}
    for i, a in enumerate(argv):
        if a.startswith("--") and a[2:] in opt and i + 1 < len(argv):
            opt[a[2:]] = argv[i + 1]
    return opt


def srgb(r, g, b):
    """Couleur sRGB (0-1) en linéaire, pour les entrées de couleur des nœuds."""
    f = lambda c: c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4
    return (f(r), f(g), f(b), 1.0)


# ---------------------------------------------------------------------------------------------
# Matériaux
# ---------------------------------------------------------------------------------------------
def principled(name, color, rough=0.5, metal=0.0, coat=0.0, coat_rough=0.1, ior=1.5):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    bsdf = m.node_tree.nodes["Principled BSDF"]
    bsdf.inputs["Base Color"].default_value = color
    bsdf.inputs["Roughness"].default_value = rough
    bsdf.inputs["Metallic"].default_value = metal
    bsdf.inputs["Coat Weight"].default_value = coat
    bsdf.inputs["Coat Roughness"].default_value = coat_rough
    bsdf.inputs["IOR"].default_value = ior
    return m


def node(tree, kind, loc, **props):
    n = tree.nodes.new(kind)
    n.location = loc
    for k, v in props.items():
        setattr(n, k, v)
    return n


def teak(name, axis, seed, light=(0.62, 0.41, 0.21), mid=(0.50, 0.31, 0.15), dark=(0.33, 0.19, 0.08)):
    """Teck huilé, fil droit : longues mèches plus ou moins foncées (bruit étiré le long du fil) et cernes
    fins (anneaux autour de l'axe du fil, loin de la planche : lignes presque droites). Fil le long de X pour
    le dessus et le dessous, de Z pour les côtés, dont le fil monte et tourne à l'onglet. Pores en léger
    relief, finition huilée satinée."""
    m = principled(name, srgb(*mid), rough=0.45, coat=0.3, coat_rough=0.3)
    t = m.node_tree
    bsdf = t.nodes["Principled BSDF"]
    co = node(t, "ShaderNodeTexCoord", (-1600, 0))
    along = (0.03, 1, 1) if axis == "X" else (1, 1, 0.03)
    # Mèches : bruit étiré le long du fil.
    st = node(t, "ShaderNodeMapping", (-1350, 250))
    st.inputs["Scale"].default_value = along
    st.inputs["Location"].default_value = (0.1 * seed, 0.37 * seed, 0.21 * seed)
    t.links.new(co.outputs["Object"], st.inputs["Vector"])
    streak = node(t, "ShaderNodeTexNoise", (-1100, 250))
    streak.inputs["Scale"].default_value = 28.0
    streak.inputs["Detail"].default_value = 7.0
    streak.inputs["Roughness"].default_value = 0.6
    t.links.new(st.outputs["Vector"], streak.inputs["Vector"])
    # Cernes : anneaux autour d'un axe parallèle au fil, à 40 cm de la planche, à peine ondulés.
    mp = node(t, "ShaderNodeMapping", (-1350, -50))
    mp.inputs["Location"].default_value = {"X": (0.0, 0.40 + 0.03 * seed, -0.28), "Z": (0.33 + 0.03 * seed, -0.38, 0.0)}[axis]
    t.links.new(co.outputs["Object"], mp.inputs["Vector"])
    wave = node(t, "ShaderNodeTexWave", (-1100, -50), wave_type="RINGS", rings_direction=axis, wave_profile="SIN")
    wave.inputs["Scale"].default_value = 60.0
    wave.inputs["Distortion"].default_value = 1.3
    wave.inputs["Detail"].default_value = 3.0
    wave.inputs["Detail Scale"].default_value = 0.35
    t.links.new(mp.outputs["Vector"], wave.inputs["Vector"])
    rings = node(t, "ShaderNodeMath", (-850, -50), operation="POWER")
    rings.inputs[1].default_value = 10.0                      # cerne fin et foncé, symétrique : pas d'effet de relief
    t.links.new(wave.outputs["Fac"], rings.inputs[0])
    fac = node(t, "ShaderNodeMath", (-650, 100), operation="MULTIPLY_ADD")
    fac.inputs[1].default_value = 0.16
    t.links.new(rings.outputs["Value"], fac.inputs[0])
    t.links.new(streak.outputs["Fac"], fac.inputs[2])
    ramp = node(t, "ShaderNodeValToRGB", (-450, 100))
    cr = ramp.color_ramp
    cr.elements[0].position, cr.elements[0].color = 0.36, srgb(*light)
    cr.elements[1].position, cr.elements[1].color = 0.78, srgb(*dark)
    e = cr.elements.new(0.52)
    e.color = srgb(*mid)
    t.links.new(fac.outputs["Value"], ramp.inputs["Fac"])
    t.links.new(ramp.outputs["Color"], bsdf.inputs["Base Color"])
    # Pores : bruit fin étiré le long du fil, en relief très léger ; le satiné varie un peu avec eux.
    pm = node(t, "ShaderNodeMapping", (-1350, -450))
    pm.inputs["Scale"].default_value = along
    t.links.new(co.outputs["Object"], pm.inputs["Vector"])
    pores = node(t, "ShaderNodeTexNoise", (-1100, -450))
    pores.inputs["Scale"].default_value = 1400.0
    pores.inputs["Detail"].default_value = 1.0
    t.links.new(pm.outputs["Vector"], pores.inputs["Vector"])
    bump = node(t, "ShaderNodeBump", (-300, -450))
    bump.inputs["Strength"].default_value = 0.06
    bump.inputs["Distance"].default_value = 0.0002
    t.links.new(pores.outputs["Fac"], bump.inputs["Height"])
    t.links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])
    return m


def stone(name):
    """Plan de travail en quartz clair, grain fin et quelques mouchetures, satiné."""
    m = principled(name, srgb(0.83, 0.80, 0.75), rough=0.32, coat=0.0)
    t = m.node_tree
    bsdf = t.nodes["Principled BSDF"]
    co = node(t, "ShaderNodeTexCoord", (-1100, 0))
    n1 = node(t, "ShaderNodeTexNoise", (-850, 100))
    n1.inputs["Scale"].default_value = 18.0
    n1.inputs["Detail"].default_value = 6.0
    vor = node(t, "ShaderNodeTexVoronoi", (-850, -200))
    vor.inputs["Scale"].default_value = 260.0
    t.links.new(co.outputs["Object"], n1.inputs["Vector"])
    t.links.new(co.outputs["Object"], vor.inputs["Vector"])
    ramp = node(t, "ShaderNodeValToRGB", (-600, 100))
    ramp.color_ramp.elements[0].color = srgb(0.78, 0.75, 0.70)
    ramp.color_ramp.elements[1].color = srgb(0.88, 0.86, 0.82)
    t.links.new(n1.outputs["Fac"], ramp.inputs["Fac"])
    spk = node(t, "ShaderNodeMath", (-600, -200), operation="LESS_THAN")
    spk.inputs[1].default_value = 0.035
    t.links.new(vor.outputs["Distance"], spk.inputs[0])
    mix = node(t, "ShaderNodeMix", (-350, 0), data_type="RGBA")
    mix.inputs["B"].default_value = srgb(0.45, 0.42, 0.38)
    t.links.new(spk.outputs["Value"], mix.inputs["Factor"])
    t.links.new(ramp.outputs["Color"], mix.inputs["A"])
    t.links.new(mix.outputs["Result"], bsdf.inputs["Base Color"])
    return m


def plaster(name):
    """Enduit à la chaux, blanc cassé chaud, nuancé et légèrement bosselé."""
    m = principled(name, srgb(0.86, 0.83, 0.78), rough=0.92)
    t = m.node_tree
    bsdf = t.nodes["Principled BSDF"]
    co = node(t, "ShaderNodeTexCoord", (-1000, 0))
    n1 = node(t, "ShaderNodeTexNoise", (-750, 100))
    n1.inputs["Scale"].default_value = 3.0
    n1.inputs["Detail"].default_value = 8.0
    n1.inputs["Roughness"].default_value = 0.6
    t.links.new(co.outputs["Object"], n1.inputs["Vector"])
    ramp = node(t, "ShaderNodeValToRGB", (-500, 100))
    ramp.color_ramp.elements[0].color = srgb(0.80, 0.76, 0.70)
    ramp.color_ramp.elements[1].color = srgb(0.90, 0.88, 0.84)
    t.links.new(n1.outputs["Fac"], ramp.inputs["Fac"])
    t.links.new(ramp.outputs["Color"], bsdf.inputs["Base Color"])
    n2 = node(t, "ShaderNodeTexNoise", (-750, -250))
    n2.inputs["Scale"].default_value = 40.0
    n2.inputs["Detail"].default_value = 10.0
    t.links.new(co.outputs["Object"], n2.inputs["Vector"])
    bump = node(t, "ShaderNodeBump", (-300, -250))
    bump.inputs["Strength"].default_value = 0.25
    bump.inputs["Distance"].default_value = 0.002
    t.links.new(n2.outputs["Fac"], bump.inputs["Height"])
    t.links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])
    return m


def screen(name, image_path):
    """Écran : capture de l'interface en émission, sous un verre brillant."""
    m = principled(name, srgb(0.0, 0.0, 0.0), rough=0.04, coat=1.0, coat_rough=0.02)
    t = m.node_tree
    bsdf = t.nodes["Principled BSDF"]
    if image_path and os.path.exists(image_path):
        tex = node(t, "ShaderNodeTexImage", (-500, -200))
        tex.image = bpy.data.images.load(image_path)
        tex.extension = "CLIP"
        t.links.new(tex.outputs["Color"], bsdf.inputs["Emission Color"])
        bsdf.inputs["Emission Strength"].default_value = 1.4
    return m


def materials(ecran):
    M = {
        "teck_dessus": teak("Teck_dessus", "X", 0),
        "teck_dessous": teak("Teck_dessous", "X", 1),
        "teck_cote_g": teak("Teck_cote_G", "Z", 2),
        "teck_cote_d": teak("Teck_cote_D", "Z", 3),
        "fr4": principled("FR4", srgb(0.55, 0.52, 0.36), rough=0.6),
        "vernis_noir": principled("Vernis_noir", srgb(0.035, 0.036, 0.04), rough=0.38, coat=0.25, coat_rough=0.2),
        "enig": principled("ENIG", srgb(0.93, 0.80, 0.52), rough=0.22, metal=1.0),
        "serigraphie": principled("Serigraphie", srgb(0.90, 0.90, 0.88), rough=0.6),
        "ecran": principled("Ecran_cadre", srgb(0.01, 0.01, 0.012), rough=0.05, coat=1.0, coat_rough=0.02),
        "membrane": principled("Membrane", srgb(0.12, 0.11, 0.10), rough=0.85),
        "hp_noir": principled("HP_noir", srgb(0.05, 0.05, 0.055), rough=0.6),
        "grille": principled("Grille", srgb(0.10, 0.10, 0.11), rough=0.45, metal=0.7),
        "capuchon": principled("Capuchon", srgb(0.92, 0.92, 0.90), rough=0.35),
        "caoutchouc": principled("Caoutchouc", srgb(0.03, 0.03, 0.03), rough=0.85),
        "inox": principled("Inox", srgb(0.80, 0.80, 0.82), rough=0.25, metal=1.0),
        "chrome": principled("Chrome", srgb(0.92, 0.92, 0.94), rough=0.06, metal=1.0),
        "laiton": principled("Laiton", srgb(0.90, 0.75, 0.42), rough=0.25, metal=1.0),
        "vis_noires": principled("Vis_noires", srgb(0.06, 0.06, 0.065), rough=0.32, metal=0.85),
        "plastique_noir": principled("Plastique_noir", srgb(0.03, 0.03, 0.032), rough=0.5),
    }
    M["ecran_ui"] = screen("Ecran_interface", ecran)
    return M


# ---------------------------------------------------------------------------------------------
# Géométrie
# ---------------------------------------------------------------------------------------------
def load_parts(export, M):
    info = json.load(open(os.path.join(export, "pieces.json"), encoding="utf-8"))
    data = np.load(os.path.join(export, "pieces.npz"))
    coll = bpy.data.collections.new("Tuner_1975")
    bpy.context.scene.collection.children.link(coll)
    for i, p in enumerate(info["pieces"]):
        v, n, t = data["v%d" % i], data["n%d" % i], data["t%d" % i]
        me = bpy.data.meshes.new(p["nom"])
        me.vertices.add(len(v))
        me.vertices.foreach_set("co", v.ravel())
        me.loops.add(t.size)
        me.loops.foreach_set("vertex_index", t.ravel())
        me.polygons.add(len(t))
        me.polygons.foreach_set("loop_start", np.arange(0, t.size, 3, dtype=np.int32))
        me.update(calc_edges=True)
        me.validate(clean_customdata=False)
        me.shade_smooth()
        me.normals_split_custom_set_from_vertices([tuple(x) for x in n])
        me.materials.append(M[p["materiau"]])
        ob = bpy.data.objects.new(p["nom"], me)
        coll.objects.link(ob)
    return info


def add_screen(info, M):
    """Zone active de l'écran 4" 800 x 480 (86,4 x 51,8 mm), centrée sur le verre, juste devant lui."""
    x0, y0, z0, x1, y1, z1 = info["ecran_verre_m"]
    cx, cz = (x0 + x1) / 2, (z0 + z1) / 2
    w, h = 0.0864, 0.05184
    bpy.ops.mesh.primitive_plane_add(size=1, location=(cx, y0 - 0.00002, cz), rotation=(math.pi / 2, 0, 0))
    ob = bpy.context.active_object
    ob.name = "Ecran_interface"
    ob.scale = (w, h, 1)
    ob.data.materials.append(M["ecran_ui"])
    return ob


def box(name, size, loc, mat, bevel=0.0):
    bpy.ops.mesh.primitive_cube_add(size=1, location=loc)
    ob = bpy.context.active_object
    ob.name = name
    ob.scale = size
    bpy.ops.object.transform_apply(scale=True)
    if bevel:
        b = ob.modifiers.new("Chanfrein", "BEVEL")
        b.width, b.segments = bevel, 3
    ob.data.materials.append(mat)
    return ob


def mug(loc, mat, angle=40.0):
    """Tasse en grès émaillé : cylindre creusé, anse en tore tournée de angle degrés vers l'arrière."""
    r, h = 0.042, 0.095
    bpy.ops.mesh.primitive_cylinder_add(vertices=96, radius=r, depth=h, location=(loc[0], loc[1], loc[2] + h / 2))
    body = bpy.context.active_object
    body.name = "Tasse"
    import bmesh
    bm = bmesh.new()
    bm.from_mesh(body.data)
    bmesh.ops.delete(bm, geom=[f for f in bm.faces if f.normal.z > 0.9], context="FACES")   # tasse ouverte en haut
    bm.to_mesh(body.data)
    bm.free()
    s = body.modifiers.new("Epaisseur", "SOLIDIFY")
    s.thickness = 0.004
    b = body.modifiers.new("Chanfrein", "BEVEL")
    b.width, b.segments = 0.0015, 3
    body.modifiers.new("Lisse", "SUBSURF").levels = 1
    bpy.ops.object.shade_smooth()
    body.data.materials.append(mat)
    a = math.radians(angle)
    bpy.ops.mesh.primitive_torus_add(major_radius=0.026, minor_radius=0.0065, major_segments=64, minor_segments=24,
                                     location=(loc[0] + (r + 0.006) * math.cos(a), loc[1] + (r + 0.006) * math.sin(a), loc[2] + h * 0.52),
                                     rotation=(math.pi / 2, 0, a))
    handle = bpy.context.active_object
    handle.name = "Tasse_anse"
    handle.scale = (0.8, 1.0, 1.0)
    bpy.ops.object.shade_smooth()
    handle.data.materials.append(mat)
    return body


def scene(info, M):
    feet_z = min(p["boite_m"][2] for p in info["pieces"])            # dessous des pieds
    top_z = feet_z
    mats = {"pierre": stone("Plan_de_travail"), "enduit": plaster("Enduit"),
            "gres": principled("Gres_emaille", srgb(0.58, 0.64, 0.58), rough=0.28, coat=0.4, coat_rough=0.15),
            "chene": teak("Planche_chene", "Z", 5, (0.74, 0.59, 0.40), (0.66, 0.51, 0.33), (0.52, 0.39, 0.25))}
    # Plan de travail en quartz, mur enduit à 15 cm derrière le poste.
    wall_y = 0.30
    box("Plan_de_travail", (2.4, 0.70, 0.04), (0.15, wall_y - 0.35, top_z - 0.02), mats["pierre"], bevel=0.002)
    box("Mur", (3.0, 0.05, 1.6), (0.15, wall_y + 0.025, top_z + 0.78), mats["enduit"])
    # Planche à découper en chêne appuyée au mur, à gauche, et tasse à droite.
    b = box("Planche_a_decouper", (0.30, 0.018, 0.40), (-0.30, wall_y - 0.06, top_z + 0.195), mats["chene"], bevel=0.004)
    b.rotation_euler = (math.radians(-12), 0, math.radians(4))
    mug((0.345, 0.19, top_z), mats["gres"])
    return top_z, wall_y


def lights(top_z):
    w = bpy.context.scene.world
    if w is None:
        w = bpy.data.worlds.new("Monde")
        bpy.context.scene.world = w
    w.use_nodes = True
    bg = w.node_tree.nodes["Background"]
    bg.inputs["Color"].default_value = srgb(0.62, 0.66, 0.72)
    bg.inputs["Strength"].default_value = 0.12
    # Fenêtre à gauche : grande source douce, lumière du jour légèrement chaude.
    bpy.ops.object.light_add(type="AREA", location=(-1.1, -0.35, top_z + 0.75))
    win = bpy.context.active_object
    win.name = "Fenetre"
    win.data.shape, win.data.size, win.data.size_y = "RECTANGLE", 1.0, 1.2
    win.data.energy = 110
    win.data.color = (1.0, 0.95, 0.88)
    win.rotation_euler = (Vector((0.13, 0.06, 0.06)) - win.location).to_track_quat("-Z", "Y").to_euler()
    # Rebouchage doux venant de la pièce, à droite et devant.
    bpy.ops.object.light_add(type="AREA", location=(1.2, -1.3, top_z + 0.9))
    fill = bpy.context.active_object
    fill.name = "Piece"
    fill.data.shape, fill.data.size, fill.data.size_y = "RECTANGLE", 1.5, 1.5
    fill.data.energy = 25
    fill.data.color = (0.92, 0.95, 1.0)
    fill.rotation_euler = (Vector((0.13, 0.06, 0.06)) - fill.location).to_track_quat("-Z", "Y").to_euler()


def camera(top_z, lens=60.0, dist=1.05, az=-27.0, el=13.0):
    target = Vector((0.135, 0.07, top_z + 0.085))
    a, e = math.radians(az), math.radians(el)
    loc = target + dist * Vector((-math.sin(a) * math.cos(e), -math.cos(a) * math.cos(e), math.sin(e)))
    bpy.ops.object.camera_add(location=loc)
    cam = bpy.context.active_object
    cam.rotation_euler = (target - loc).to_track_quat("-Z", "Y").to_euler()
    cam.data.lens = lens
    cam.data.dof.use_dof = True
    bpy.ops.object.empty_add(location=(0.20, 0.0, top_z + 0.075))
    focus = bpy.context.active_object
    focus.name = "Mise_au_point"
    cam.data.dof.focus_object = focus
    cam.data.dof.aperture_fstop = 5.6
    bpy.context.scene.camera = cam
    return cam


def render_setup(samples, res):
    sc = bpy.context.scene
    sc.render.engine = "CYCLES"
    prefs = bpy.context.preferences.addons["cycles"].preferences
    try:
        prefs.compute_device_type = "METAL"
        prefs.get_devices()
        for d in prefs.devices:
            d.use = True
        sc.cycles.device = "GPU"
    except Exception as exc:  # pas de GPU : rendu sur le processeur
        print("GPU indisponible (%s), rendu CPU" % exc)
    sc.cycles.samples = samples
    sc.cycles.use_adaptive_sampling = True
    sc.cycles.use_denoising = True
    sc.cycles.max_bounces = 8
    w, h = (int(x) for x in res.lower().split("x"))
    sc.render.resolution_x, sc.render.resolution_y, sc.render.resolution_percentage = w, h, 100
    sc.render.image_settings.file_format = "PNG"
    sc.view_settings.view_transform = "AgX"
    for look in ("AgX - Medium High Contrast", "Medium High Contrast"):
        try:
            sc.view_settings.look = look
            break
        except Exception:
            pass
    sc.view_settings.exposure = -0.3
    print("Rendu : look", sc.view_settings.look, flush=True)


def main():
    opt = args()
    bpy.ops.wm.read_factory_settings(use_empty=True)
    M = materials(opt["ecran"])
    info = load_parts(opt["export"], M)
    add_screen(info, M)
    top_z, _ = scene(info, M)
    lights(top_z)
    camera(top_z)
    render_setup(int(opt["samples"]), opt["res"])
    if opt["blend"]:
        bpy.ops.wm.save_as_mainfile(filepath=os.path.abspath(opt["blend"]))
    bpy.context.scene.render.filepath = os.path.abspath(opt["out"])
    bpy.ops.render.render(write_still=True)
    print("Rendu écrit :", opt["out"], flush=True)


if __name__ == "__main__":
    main()
