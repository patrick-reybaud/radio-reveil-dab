# -*- coding: utf-8 -*-
"""
Vue réaliste du « Tuner 1975 » (version basse) sur le plan de travail d'une cuisine : crédence en
carreaux émaillés, évier et robinet en laiton sous une fenêtre, meubles bas peints. Scène Blender
entièrement procédurale (aucune texture téléchargée), rendu Cycles. Reprend le chargement des pièces
et les matériaux du poste de rendu_interieur.py.

Lancement, depuis la racine du dépôt :
  LANG=fr_FR.UTF-8 /Applications/FreeCAD.app/Contents/Resources/bin/python \
      mechanical/variante_compacte/export_rendu.py /tmp/rendu_export
  blender -b -P mechanical/variante_compacte/rendu_cuisine.py -- \
      --export /tmp/rendu_export --out mechanical/variante_compacte/compact_rendu_cuisine.png
Options : --ecran <png> (capture de l'interface), --samples N, --res LxH, --blend <fichier .blend à garder>.
"""
import math
import os
import random
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.dont_write_bytecode = True
import rendu_interieur as R  # noqa: E402
from rendu_interieur import box, node, principled, srgb  # noqa: E402

WALL_Y = 0.335          # mur derrière le poste (l'antenne recule à 0,147)
FRONT_Y = -0.30         # chant avant du plan de travail
WIN = (-1.16, -0.40, 0.20, 1.15)     # fenêtre : x0, x1, z0, z1 au-dessus du plan de travail
SINK = (-1.04, -0.49, -0.17, 0.16)   # cuve : x0, x1, y0, y1


# ---------------------------------------------------------------------------------------------
# Matériaux
# ---------------------------------------------------------------------------------------------
def wood(name, axis, seed, light, mid, dark, rings=0.05, rough=0.42):
    """Bois huilé : le teck de rendu_interieur, avec des cernes plus discrets et plus irréguliers."""
    m = R.teak(name, axis, seed, light, mid, dark)
    t = m.node_tree
    for n in t.nodes:
        if n.type == "MATH" and n.operation == "MULTIPLY_ADD":
            n.inputs[1].default_value = rings
        elif n.type == "TEX_WAVE":
            n.inputs["Scale"].default_value = 34.0
            n.inputs["Distortion"].default_value = 4.0
            n.inputs["Detail Scale"].default_value = 0.8
        elif n.type == "MATH" and n.operation == "POWER":
            n.inputs[1].default_value = 3.0
    t.nodes["Principled BSDF"].inputs["Roughness"].default_value = rough
    return m


def marble(name):
    """Marbre blanc veiné de gris, poli satiné."""
    m = principled(name, srgb(0.88, 0.87, 0.85), rough=0.16)
    t = m.node_tree
    bsdf = t.nodes["Principled BSDF"]
    co = node(t, "ShaderNodeTexCoord", (-1500, 0))
    mp = node(t, "ShaderNodeMapping", (-1300, 0))
    mp.inputs["Rotation"].default_value = (0, 0, math.radians(32))
    mp.inputs["Scale"].default_value = (1.0, 2.1, 1.0)
    t.links.new(co.outputs["Object"], mp.inputs["Vector"])

    def veins(scale, width, dist, y):
        n = node(t, "ShaderNodeTexNoise", (-1050, y))
        n.inputs["Scale"].default_value = scale
        n.inputs["Detail"].default_value = 9.0
        n.inputs["Roughness"].default_value = 0.55
        n.inputs["Distortion"].default_value = dist
        t.links.new(mp.outputs["Vector"], n.inputs["Vector"])
        s = node(t, "ShaderNodeMath", (-850, y), operation="SUBTRACT")
        s.inputs[1].default_value = 0.5
        a = node(t, "ShaderNodeMath", (-700, y), operation="ABSOLUTE")
        r = node(t, "ShaderNodeValToRGB", (-550, y))
        r.color_ramp.elements[0].position, r.color_ramp.elements[0].color = 0.0, (1, 1, 1, 1)
        r.color_ramp.elements[1].position, r.color_ramp.elements[1].color = width, (0, 0, 0, 1)
        t.links.new(n.outputs["Fac"], s.inputs[0])
        t.links.new(s.outputs["Value"], a.inputs[0])
        t.links.new(a.outputs["Value"], r.inputs["Fac"])
        return r.outputs["Color"]

    big, fine = veins(2.2, 0.045, 0.9, 200), veins(6.0, 0.020, 0.6, -150)
    cloud = node(t, "ShaderNodeTexNoise", (-1050, -450))
    cloud.inputs["Scale"].default_value = 3.0
    cloud.inputs["Detail"].default_value = 5.0
    t.links.new(mp.outputs["Vector"], cloud.inputs["Vector"])
    base = node(t, "ShaderNodeMix", (-300, -300), data_type="RGBA")
    base.inputs["A"].default_value, base.inputs["B"].default_value = srgb(0.90, 0.89, 0.87), srgb(0.80, 0.80, 0.79)
    t.links.new(cloud.outputs["Fac"], base.inputs["Factor"])
    last = base.outputs["Result"]
    for vein, color, k, x in ((big, (0.50, 0.50, 0.51), 0.55, -120), (fine, (0.62, 0.61, 0.60), 0.35, 60)):
        f = node(t, "ShaderNodeMath", (x - 80, 250), operation="MULTIPLY")
        f.inputs[1].default_value = k
        t.links.new(vein, f.inputs[0])
        mix = node(t, "ShaderNodeMix", (x, 0), data_type="RGBA")
        mix.inputs["B"].default_value = srgb(*color)
        t.links.new(f.outputs["Value"], mix.inputs["Factor"])
        t.links.new(last, mix.inputs["A"])
        last = mix.outputs["Result"]
    t.links.new(last, bsdf.inputs["Base Color"])
    return m


def glaze(name):
    """Carreau émaillé fait main : teinte et relief propres à chaque carreau, émail brillant."""
    m = principled(name, srgb(0.86, 0.85, 0.80), rough=0.14, coat=0.6, coat_rough=0.05)
    t = m.node_tree
    bsdf = t.nodes["Principled BSDF"]
    info = node(t, "ShaderNodeObjectInfo", (-1300, 200))
    ramp = node(t, "ShaderNodeValToRGB", (-900, 250))
    cr = ramp.color_ramp
    cr.elements[0].color, cr.elements[1].color = srgb(0.77, 0.775, 0.73), srgb(0.90, 0.89, 0.85)
    e = cr.elements.new(0.45)
    e.color = srgb(0.85, 0.84, 0.79)
    t.links.new(info.outputs["Random"], ramp.inputs["Fac"])
    co = node(t, "ShaderNodeTexCoord", (-1300, -100))
    add = node(t, "ShaderNodeVectorMath", (-1100, -100), operation="ADD")
    sc = node(t, "ShaderNodeVectorMath", (-1200, -300), operation="SCALE")
    sc.inputs[0].default_value = (37.0, 11.0, 23.0)
    t.links.new(info.outputs["Random"], sc.inputs["Scale"])
    t.links.new(co.outputs["Object"], add.inputs[0])
    t.links.new(sc.outputs["Vector"], add.inputs[1])
    cloud = node(t, "ShaderNodeTexNoise", (-900, -50))
    cloud.inputs["Scale"].default_value = 14.0
    cloud.inputs["Detail"].default_value = 4.0
    t.links.new(add.outputs["Vector"], cloud.inputs["Vector"])
    mix = node(t, "ShaderNodeMix", (-500, 150), data_type="RGBA", blend_type="MULTIPLY")
    mix.inputs["Factor"].default_value = 0.22
    t.links.new(ramp.outputs["Color"], mix.inputs["A"])
    t.links.new(cloud.outputs["Color"], mix.inputs["B"])
    t.links.new(mix.outputs["Result"], bsdf.inputs["Base Color"])
    wavy = node(t, "ShaderNodeTexNoise", (-900, -350))
    wavy.inputs["Scale"].default_value = 24.0
    wavy.inputs["Detail"].default_value = 2.0
    t.links.new(add.outputs["Vector"], wavy.inputs["Vector"])
    bump = node(t, "ShaderNodeBump", (-400, -350))
    bump.inputs["Strength"].default_value = 0.35
    bump.inputs["Distance"].default_value = 0.0016
    t.links.new(wavy.outputs["Fac"], bump.inputs["Height"])
    t.links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])
    t.links.new(bump.outputs["Normal"], bsdf.inputs["Coat Normal"])
    return m


def bumpy(m, scale, strength, distance, detail=4.0):
    """Ajoute un relief fin à un matériau uni."""
    t = m.node_tree
    co = node(t, "ShaderNodeTexCoord", (-900, -300))
    n = node(t, "ShaderNodeTexNoise", (-700, -300))
    n.inputs["Scale"].default_value = scale
    n.inputs["Detail"].default_value = detail
    b = node(t, "ShaderNodeBump", (-350, -300))
    b.inputs["Strength"].default_value = strength
    b.inputs["Distance"].default_value = distance
    t.links.new(co.outputs["Object"], n.inputs["Vector"])
    t.links.new(n.outputs["Fac"], b.inputs["Height"])
    t.links.new(b.outputs["Normal"], t.nodes["Principled BSDF"].inputs["Normal"])
    return m


def garden(name):
    """Dehors flou et surexposé : feuillage en bas, ciel clair en haut."""
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    t = m.node_tree
    t.nodes.clear()
    out = node(t, "ShaderNodeOutputMaterial", (300, 0))
    em = node(t, "ShaderNodeEmission", (100, 0))
    em.inputs["Strength"].default_value = 3.2
    co = node(t, "ShaderNodeTexCoord", (-900, 0))
    n = node(t, "ShaderNodeTexNoise", (-700, -150))
    n.inputs["Scale"].default_value = 2.6
    n.inputs["Detail"].default_value = 3.0
    sep = node(t, "ShaderNodeSeparateXYZ", (-700, 100))
    add = node(t, "ShaderNodeMath", (-450, 0), operation="MULTIPLY_ADD")
    add.inputs[1].default_value = 0.9
    ramp = node(t, "ShaderNodeValToRGB", (-250, 0))
    cr = ramp.color_ramp
    cr.elements[0].position, cr.elements[0].color = 0.35, srgb(0.42, 0.52, 0.30)
    cr.elements[1].position, cr.elements[1].color = 0.95, srgb(0.93, 0.96, 1.0)
    e = cr.elements.new(0.62)
    e.color = srgb(0.70, 0.78, 0.56)
    t.links.new(co.outputs["Object"], n.inputs["Vector"])
    t.links.new(co.outputs["Object"], sep.inputs["Vector"])
    t.links.new(n.outputs["Fac"], add.inputs[0])
    t.links.new(sep.outputs["Z"], add.inputs[2])
    t.links.new(add.outputs["Value"], ramp.inputs["Fac"])
    t.links.new(ramp.outputs["Color"], em.inputs["Color"])
    t.links.new(em.outputs["Emission"], out.inputs["Surface"])
    return m


# ---------------------------------------------------------------------------------------------
# Formes
# ---------------------------------------------------------------------------------------------
def obj(name, me, mat, loc=(0, 0, 0), rot=(0, 0, 0), smooth=True):
    ob = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(ob)
    ob.location, ob.rotation_euler = loc, rot
    if mat is not None:
        me.materials.append(mat)
    if smooth:
        me.shade_smooth()
    return ob


def lathe(name, profile, mat, loc=(0, 0, 0), segs=96, subsurf=1):
    """Solide de révolution d'axe z ; profile : points (r, z), r = 0 admis aux extrémités."""
    verts, rows, faces = [], [], []
    for r, z in profile:
        if r < 1e-6:
            rows.append([len(verts)] * segs)
            verts.append((0, 0, z))
        else:
            rows.append(list(range(len(verts), len(verts) + segs)))
            verts += [(r * math.cos(2 * math.pi * k / segs), r * math.sin(2 * math.pi * k / segs), z) for k in range(segs)]
    for a, b in zip(rows, rows[1:]):
        for k in range(segs):
            q = [a[k], a[(k + 1) % segs], b[(k + 1) % segs], b[k]]
            q = [v for i, v in enumerate(q) if v not in q[:i]]
            if len(q) > 2:
                faces.append(q)
    me = bpy.data.meshes.new(name)
    me.from_pydata(verts, [], faces)
    bm = bmesh.new()
    bm.from_mesh(me)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bm.to_mesh(me)
    bm.free()
    ob = obj(name, me, mat, loc)
    if subsurf:
        ob.modifiers.new("Lisse", "SUBSURF").render_levels = subsurf
    return ob


def tube(name, points, radius, mat, res=8):
    """Tube rond le long d'une ligne de points."""
    cu = bpy.data.curves.new(name, "CURVE")
    cu.dimensions, cu.bevel_depth, cu.bevel_resolution, cu.use_fill_caps = "3D", radius, res, True
    sp = cu.splines.new("POLY")
    sp.points.add(len(points) - 1)
    for q, p in zip(sp.points, points):
        q.co = (*p, 1)
    sp.use_smooth = True
    cu.materials.append(mat)
    ob = bpy.data.objects.new(name, cu)
    bpy.context.scene.collection.objects.link(ob)
    return ob


def rounded_board(name, w, h, t, r, mat, hole=None):
    """Planche à découper aux coins arrondis, debout dans le plan xz, percée d'un trou de suspension."""
    cu = bpy.data.curves.new(name, "CURVE")
    cu.dimensions, cu.fill_mode, cu.extrude, cu.bevel_depth, cu.bevel_resolution = "2D", "BOTH", t / 2 - 0.002, 0.002, 3

    def spline(pts):
        sp = cu.splines.new("POLY")
        sp.points.add(len(pts) - 1)
        for q, p in zip(sp.points, pts):
            q.co = (p[0], p[1], 0, 1)
        sp.use_cyclic_u = True

    pts = []
    for cx, cy, a0 in ((w / 2 - r, h - r, 0), (-w / 2 + r, h - r, 90), (-w / 2 + r, r, 180), (w / 2 - r, r, 270)):
        pts += [(cx + r * math.cos(math.radians(a0 + 7.5 * k)), cy + r * math.sin(math.radians(a0 + 7.5 * k))) for k in range(13)]
    spline(pts)
    if hole:
        spline([(hole[0] + hole[2] * math.cos(k * math.pi / 24), hole[1] + hole[2] * math.sin(k * math.pi / 24)) for k in range(48)])
    ob = bpy.data.objects.new(name, cu)
    bpy.context.scene.collection.objects.link(ob)
    bpy.ops.object.select_all(action="DESELECT")
    ob.select_set(True)
    bpy.context.view_layer.objects.active = ob
    bpy.ops.object.convert(target="MESH")
    ob = bpy.context.active_object
    ob.data.transform(Matrix.Rotation(math.pi / 2, 4, "X"))     # plan xy -> plan xz
    ob.data.materials.clear()
    ob.data.materials.append(mat)
    return ob


# ---------------------------------------------------------------------------------------------
# Cuisine
# ---------------------------------------------------------------------------------------------
def counter(z, mats):
    """Plan de travail de 4 cm en marbre, évidé pour une cuve sous plan en inox."""
    top = box("Plan_de_travail", (4.4, WALL_Y - FRONT_Y, 0.04), (-0.4, (WALL_Y + FRONT_Y) / 2, z - 0.02), mats["marbre"])
    x0, x1, y0, y1 = SINK
    cut = box("Coupe_evier", (x1 - x0, y1 - y0, 0.2), ((x0 + x1) / 2, (y0 + y1) / 2, z), mats["marbre"])
    v = cut.modifiers.new("Rayon", "BEVEL")
    v.width, v.segments, v.affect = 0.02, 6, "EDGES"
    cut.hide_render = True
    b = top.modifiers.new("Evier", "BOOLEAN")
    b.operation, b.object = "DIFFERENCE", cut
    e = top.modifiers.new("Arrondi", "BEVEL")
    e.width, e.segments, e.limit_method = 0.003, 4, "ANGLE"
    # Cuve : fond et quatre parois, un peu plus large que l'ouverture.
    d, t, g = 0.19, 0.002, 0.004
    cx, cy, w, l = (x0 + x1) / 2, (y0 + y1) / 2, x1 - x0 + 2 * g, y1 - y0 + 2 * g
    zc = z - 0.04 - d / 2
    box("Cuve_fond", (w, l, t), (cx, cy, z - 0.04 - d), mats["inox"])
    for n, s, p in (("g", (t, l, d), (cx - w / 2, cy, zc)), ("d", (t, l, d), (cx + w / 2, cy, zc)),
                    ("av", (w, t, d), (cx, cy - l / 2, zc)), ("ar", (w, t, d), (cx, cy + l / 2, zc))):
        box("Cuve_" + n, s, p, mats["inox"])


def tap(z, mats):
    """Mitigeur col de cygne en laiton brossé, derrière la cuve."""
    x, y = (SINK[0] + SINK[1]) / 2 + 0.02, SINK[3] + 0.065
    lathe("Robinet_pied", [(0, 0), (0.027, 0), (0.027, 0.006), (0.0225, 0.010), (0.0215, 0.075), (0.018, 0.082), (0, 0.082)],
          mats["laiton_brosse"], (x, y, z), subsurf=0)
    h, r = 0.27, 0.085
    pts = [(x, y, z + 0.07), (x, y, z + h)]
    pts += [(x, y - r + r * math.cos(a), z + h + r * math.sin(a)) for a in (math.pi * k / 40 for k in range(1, 41))]
    pts += [(x, y - 2 * r, z + h - 0.045)]
    tube("Robinet_col", pts, 0.0115, mats["laiton_brosse"])
    tube("Robinet_bec", [(x, y - 2 * r, z + h - 0.040), (x, y - 2 * r, z + h - 0.068)], 0.0135, mats["laiton_brosse"])
    tube("Robinet_levier", [(x + 0.018, y, z + 0.052), (x + 0.045, y, z + 0.056), (x + 0.105, y - 0.004, z + 0.083)], 0.0052, mats["laiton_brosse"])


def tiles(z, mats):
    """Crédence : carreaux de 130 x 65 mm posés à joints décalés, chacun à peine de travers."""
    rnd = random.Random(1975)
    w, h, t, j = 0.130, 0.065, 0.009, 0.0025
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    bmesh.ops.scale(bm, vec=(w, t, h), verts=bm.verts)
    bmesh.ops.bevel(bm, geom=list(bm.edges), offset=0.0016, segments=3, profile=0.5, affect="EDGES")
    me = bpy.data.meshes.new("Carreau")
    bm.to_mesh(me)
    bm.free()
    me.materials.append(mats["email"])
    me.shade_smooth()
    wx0, wx1, wz0, _ = WIN
    margin = 0.045
    for n, a, b, c, d in (("g", -2.6, wx0 - margin, 0.0, 1.16), ("d", wx1 + margin, 1.8, 0.0, 1.16), ("bas", wx0 - margin, wx1 + margin, 0.0, wz0 - 0.02)):
        box("Joints_" + n, (b - a, 0.006, d - c), ((a + b) / 2, WALL_Y - 0.0035, z + (c + d) / 2), mats["joint"])
    coll = bpy.data.collections.new("Credence")
    bpy.context.scene.collection.children.link(coll)
    for row in range(17):
        cz = z + 0.004 + h / 2 + row * (h + j)
        x = -2.5 + (0.5 * (w + j) if row % 2 else 0.0)
        while x < 1.75:
            a, b = x - w / 2, x + w / 2
            in_win = cz + h / 2 > z + wz0 - margin and b > wx0 - margin and a < wx1 + margin
            lo, hi = a, b
            if in_win:                                  # carreau coupé au ras de l'habillage de la fenêtre
                if a < wx0 - margin:
                    hi = wx0 - margin
                elif b > wx1 + margin:
                    lo = wx1 + margin
                else:
                    x += w + j
                    continue
            if hi - lo > 0.008:
                ob = bpy.data.objects.new("Carreau", me)
                ob.location = ((lo + hi) / 2 + rnd.uniform(-1, 1) * 0.0005, WALL_Y - t / 2 + rnd.uniform(-1, 1) * 0.0006, cz + rnd.uniform(-1, 1) * 0.0004)
                ob.rotation_euler = (math.radians(rnd.gauss(0, 0.45)), math.radians(rnd.gauss(0, 0.12)), math.radians(rnd.gauss(0, 0.45)))
                ob.scale = ((hi - lo) / w, 1, 1)
                coll.objects.link(ob)
            x += w + j


def wall_and_window(z, mats):
    """Mur percé d'une fenêtre à deux vantaux peints en blanc, jardin flou derrière."""
    x0, x1, z0, z1 = WIN
    th, y = 0.16, WALL_Y + 0.08 + 0.001
    for n, a, b, c, d in (("g", -2.6, x0, -1.0, 2.2), ("d", x1, 1.8, -1.0, 2.2), ("bas", x0, x1, -1.0, z0), ("haut", x0, x1, z1, 2.2)):
        box("Mur_" + n, (b - a, th, d - c), ((a + b) / 2, y, z + (c + d) / 2), mats["joint"])
    f, dp = 0.045, 0.05
    yw = WALL_Y + 0.095
    white = mats["blanc"]
    for n, s, p in (("g", (f, dp, z1 - z0), (x0 + f / 2, yw, (z0 + z1) / 2)), ("d", (f, dp, z1 - z0), (x1 - f / 2, yw, (z0 + z1) / 2)),
                    ("b", (x1 - x0 - 2 * f, dp, f), ((x0 + x1) / 2, yw, z0 + f / 2)), ("h", (x1 - x0 - 2 * f, dp, f), ((x0 + x1) / 2, yw, z1 - f / 2)),
                    ("m", (0.062, dp + 0.008, z1 - z0), ((x0 + x1) / 2, yw - 0.004, (z0 + z1) / 2)),
                    ("pb", (x1 - x0 - 2 * f, 0.022, 0.022), ((x0 + x1) / 2, yw, z0 + 0.50))):
        box("Fenetre_" + n, s, (p[0], p[1], z + p[2]), white, bevel=0.003)
    # Habillage et tablette.
    k = 0.042
    for n, s, p in (("g", (k, 0.018, z1 - z0 + 2 * k), (x0 - k / 2, WALL_Y - 0.006, (z0 + z1) / 2)),
                    ("d", (k, 0.018, z1 - z0 + 2 * k), (x1 + k / 2, WALL_Y - 0.006, (z0 + z1) / 2))):
        box("Habillage_" + n, s, (p[0], p[1], z + p[2]), white, bevel=0.002)
    box("Tablette", (x1 - x0 + 2 * k + 0.03, 0.135, 0.022), ((x0 + x1) / 2, WALL_Y + 0.035, z + z0 - 0.011), white, bevel=0.003)
    bpy.ops.mesh.primitive_plane_add(size=1, location=((x0 + x1) / 2 - 0.5, WALL_Y + 1.1, z + 0.5), rotation=(math.pi / 2, 0, 0))
    bg = bpy.context.active_object
    bg.name = "Jardin"
    bg.scale = (5.0, 3.0, 1)
    bpy.ops.object.transform_apply(scale=True, rotation=True)
    bg.data.materials.append(garden("Jardin"))
    bg.visible_shadow = False                     # le soleil passe à travers le décor


def cabinets(z, mats):
    """Meubles bas : façades à cadre peintes, boutons en laiton, plinthe en retrait."""
    yf = FRONT_Y + 0.022                          # devant des portes, plan de travail débordant de 22 mm
    box("Caisson", (4.4, 0.55, 0.74), (-0.4, yf + 0.020 + 0.275, z - 0.04 - 0.37), mats["caisson"])
    box("Plinthe", (4.4, 0.45, 0.10), (-0.4, yf + 0.07 + 0.225, z - 0.83), mats["caisson"])
    x, w, gap, rail = -2.40, 0.50, 0.0035, 0.062
    paint = mats["peinture"]
    i = 0
    while x < 1.7:
        for zt, zb in ((-0.046, -0.200), (-0.2035, -0.775)):          # tiroir puis porte
            cx, cz, ww, hh = x + w / 2, z + (zt + zb) / 2, w - gap, zt - zb
            box("Panneau", (ww - 0.02, 0.010, hh - 0.02), (cx, yf + 0.014, cz), paint)
            for s, p in (((rail, 0.020, hh), (cx - ww / 2 + rail / 2, yf + 0.010, cz)), ((rail, 0.020, hh), (cx + ww / 2 - rail / 2, yf + 0.010, cz)),
                         ((ww - 2 * rail, 0.020, 0.045), (cx, yf + 0.010, z + zt - 0.0225)), ((ww - 2 * rail, 0.020, 0.045), (cx, yf + 0.010, z + zb + 0.0225))):
                box("Cadre", s, p, paint, bevel=0.0012)
        knob = [(0, 0), (0.0065, 0), (0.0055, 0.012), (0.0145, 0.018), (0.0155, 0.023), (0.012, 0.027), (0, 0.028)]
        for kx, kz in ((x + w / 2, -0.123), (x + (w - 0.045 if i % 2 == 0 else 0.045), -0.265)):
            k = lathe("Bouton_meuble", knob, mats["laiton_brosse"], (kx, yf, z + kz), segs=48)
            k.rotation_euler = (math.pi / 2, 0, 0)
        x += w
        i += 1


def lemon(loc, rot, mat, s=1.0):
    prof = []
    for k in range(25):
        a = math.pi * k / 24
        r, zz = 0.0275 * math.sin(a) ** 0.92, -0.036 * math.cos(a)
        tip = max(0.0, abs(zz) - 0.028) / 0.008
        prof.append((max(r, 0.0), zz + math.copysign(0.0075 * tip ** 1.6, zz)))
    prof[0], prof[-1] = (0, prof[0][1]), (0, prof[-1][1])
    ob = lathe("Citron", prof, mat, loc, segs=48)
    ob.rotation_euler = rot
    ob.scale = (s, s, s)
    return ob


def props(z, mats):
    rnd = random.Random(7)
    # Planches à découper appuyées à la crédence, à droite du poste.
    for name, w, h, t, r, mat, x, y, lean, hole in (
            ("Planche_chene", 0.235, 0.345, 0.018, 0.030, mats["chene"], 0.395, WALL_Y - 0.085, 11.0, (0.0, 0.312, 0.011)),
            ("Planche_noyer", 0.165, 0.250, 0.016, 0.070, mats["noyer"], 0.475, WALL_Y - 0.112, 12.5, (0.0, 0.212, 0.010))):
        b = rounded_board(name, w, h, t, r, mat, hole)
        b.location = (x, y, z + 0.0035)
        b.rotation_euler = (math.radians(-lean), 0, 0)
    # Coupe de citrons.
    bx, by = -0.275, -0.035
    lathe("Coupe", [(0, 0.004), (0.036, 0.004), (0.038, 0), (0.043, 0), (0.045, 0.007), (0.070, 0.022), (0.098, 0.048), (0.110, 0.071), (0.1125, 0.0735),
                    (0.1145, 0.0715), (0.103, 0.046), (0.074, 0.0165), (0.048, 0.010), (0, 0.010)][::-1], mats["gres_bleu"], (bx, by, z), segs=128)
    for dx, dy, dz, a, b, c, s in ((-0.040, -0.026, 0.046, 1.5, 0.2, 0.4, 1.0), (0.036, -0.030, 0.046, 1.4, 0.1, 2.2, 1.04), (-0.004, 0.040, 0.047, 1.65, 0.0, 1.2, 0.98),
                                   (0.004, -0.004, 0.088, 1.35, 0.25, 2.9, 1.02)):
        lemon((bx + dx, by + dy, z + dz), (a, b, c), mats["citron"], s)
    # Pot à ustensiles, à gauche du poste.
    px, py = -0.165, WALL_Y - 0.095
    lathe("Pot", [(0, 0.006), (0.044, 0.006), (0.050, 0), (0.054, 0.004), (0.0565, 0.03), (0.0565, 0.135), (0.0585, 0.142), (0.0555, 0.146), (0.052, 0.142), (0.052, 0.03),
                  (0.046, 0.012), (0, 0.012)], mats["gres_blanc"], (px, py, z), segs=128)
    spoon = [(0, -0.004), (0.0042, -0.002), (0.0055, 0.03), (0.0048, 0.15), (0.0058, 0.215), (0.0085, 0.232), (0.004, 0.245), (0, 0.246)]
    for dx, dy, tx, ty, kind, mat in ((-0.016, 0.020, 6, -5, "cuillere", "hetre"), (0.010, 0.026, 8, 3, "spatule", "noyer"), (-0.034, -0.016, -4, -17, "cuillere", "chene"),
                                      (0.034, -0.006, -2, 13, "metal", "inox")):
        rot = (math.radians(-tx), math.radians(ty), rnd.uniform(-0.4, 0.4))
        base = (px + dx * 0.6, py + dy * 0.6, z + 0.018)
        if kind == "metal":
            h = lathe("Ustensile", [(0, 0), (0.0045, 0.002), (0.0045, 0.20), (0.003, 0.21), (0, 0.211)], mats[mat], base, segs=32)
        else:
            h = lathe("Ustensile", spoon, mats[mat], base, segs=32)
        h.rotation_euler = rot
        bpy.ops.mesh.primitive_uv_sphere_add(segments=48, ring_count=24, radius=1)
        head = bpy.context.active_object
        head.name = "Ustensile_tete"
        head.scale = {"cuillere": (0.026, 0.0065, 0.038), "spatule": (0.028, 0.004, 0.050), "metal": (0.030, 0.012, 0.032)}[kind]
        bpy.ops.object.shade_smooth()
        head.parent = h
        head.location = (0, 0, 0.262 if kind != "metal" else 0.232)
        head.data.materials.append(mats[mat])
    # Tasse de café devant, à droite.
    mx, my = 0.352, 0.085
    R.mug((mx, my, z), mats["gres_vert"], angle=-20.0)
    bpy.ops.mesh.primitive_cylinder_add(vertices=96, radius=0.0385, depth=0.001, location=(mx, my, z + 0.078))
    bpy.context.active_object.data.materials.append(mats["cafe"])
    # Basilic en pot sur la tablette de la fenêtre.
    herb(Vector((WIN[1] - 0.13, WALL_Y + 0.026, z + WIN[2])), mats, rnd)


def herb(o, mats, rnd):
    lathe("Pot_terre", [(0, 0), (0.036, 0), (0.046, 0.070), (0.050, 0.071), (0.051, 0.088), (0.046, 0.089), (0.044, 0.078), (0, 0.078)], mats["terre_cuite"], o, segs=64, subsurf=0)
    # Feuille : petite grille bombée en pointe.
    nu, nv = 8, 6
    verts, faces = [], []
    for i in range(nu + 1):
        u = i / nu
        wd = 0.5 * math.sin(math.pi * u ** 0.8) ** 0.8 if 0 < u < 1 else 0.0
        for j in range(nv + 1):
            v = 2 * j / nv - 1
            verts.append((wd * v * 0.78, u, -0.30 * u * u + 0.12 * math.sin(math.pi * u) * (1 - v * v)))
    for i in range(nu):
        for j in range(nv):
            a = i * (nv + 1) + j
            faces.append((a, a + 1, a + nv + 2, a + nv + 1))
    me = bpy.data.meshes.new("Feuille")
    me.from_pydata(verts, [], faces)
    me.materials.append(mats["feuille"])
    me.shade_smooth()
    for _ in range(16):
        a, spread, hgt = rnd.uniform(0, 2 * math.pi), rnd.uniform(0.01, 0.065), rnd.uniform(0.06, 0.13)
        tip = o + Vector((spread * math.cos(a), spread * math.sin(a) * 0.8, 0.080 + hgt))
        root = o + Vector((0.2 * spread * math.cos(a), 0.2 * spread * math.sin(a), 0.076))
        mid = (tip + root) / 2 + Vector((0, 0, 0.012))
        tube("Tige", [root, mid, tip], 0.0013, mats["feuille"], res=3)
        for lv in range(5):
            c = root.lerp(tip, 0.30 + 0.175 * lv)
            for side in range(2 if lv < 4 else 4):
                b = a + lv * math.pi / 2 + side * (math.pi if lv < 4 else math.pi / 2) + rnd.uniform(-0.3, 0.3)
                s = rnd.uniform(0.040, 0.060) * (1.0 if lv < 4 else 0.65)
                f = bpy.data.objects.new("Feuille", me)
                f.location = c
                f.rotation_euler = (math.radians(rnd.uniform(5, 45)), math.radians(rnd.uniform(-20, 20)), b)
                f.scale = (s, s, s)
                bpy.context.scene.collection.objects.link(f)


def lights(z):
    sc = bpy.context.scene
    w = sc.world or bpy.data.worlds.new("Monde")
    sc.world = w
    w.use_nodes = True
    bg = w.node_tree.nodes["Background"]
    bg.inputs["Color"].default_value = srgb(0.66, 0.64, 0.62)
    bg.inputs["Strength"].default_value = 0.11

    def area(name, loc, target, sx, sy, energy, color):
        d = bpy.data.lights.new(name, "AREA")
        d.shape, d.size, d.size_y, d.energy, d.color = "RECTANGLE", sx, sy, energy, color
        ob = bpy.data.objects.new(name, d)
        sc.collection.objects.link(ob)
        ob.location = loc
        ob.rotation_euler = (Vector(target) - Vector(loc)).to_track_quat("-Z", "Y").to_euler()
        ob.visible_camera = False
        return ob

    x0, x1, z0, z1 = WIN
    # Jour entrant par la fenêtre, au-dessus de l'évier.
    win = area("Jour_fenetre", ((x0 + x1) / 2, WALL_Y + 0.20, z + (z0 + z1) / 2 + 0.1), (0.2, -0.5, z - 0.1), x1 - x0, z1 - z0, 26, (0.96, 0.98, 1.0))
    win.visible_glossy = False
    # Soleil par la fenêtre : une tache de lumière sur le plan de travail, à gauche du poste, sans toucher la façade.
    d = bpy.data.lights.new("Soleil", "SUN")
    d.energy, d.color, d.angle = 11.0, (1.0, 0.87, 0.70), math.radians(1.2)
    sun = bpy.data.objects.new("Soleil", d)
    sc.collection.objects.link(sun)
    sun.rotation_euler = Vector((0.45, -0.55, -0.70)).to_track_quat("-Z", "Y").to_euler()
    # Deuxième fenêtre de la pièce, hors champ, à gauche et devant : lumière principale sur la façade.
    area("Jour_piece", (-1.25, -1.25, z + 1.05), (0.12, 0.04, z + 0.05), 0.9, 1.1, 44, (1.0, 0.95, 0.87))
    # Plafonnier très doux, côté droit.
    area("Piece", (1.3, -1.3, z + 1.5), (0.15, 0.05, z + 0.05), 1.4, 1.4, 11, (1.0, 0.93, 0.84))


def camera(z, lens=42.0, dist=1.05, az=35.0, el=9.5):
    target = Vector((0.045, 0.06, z + 0.110))
    a, e = math.radians(az), math.radians(el)
    loc = target + dist * Vector((math.sin(a) * math.cos(e), -math.cos(a) * math.cos(e), math.sin(e)))
    d = bpy.data.cameras.new("Camera")
    cam = bpy.data.objects.new("Camera", d)
    bpy.context.scene.collection.objects.link(cam)
    cam.location = loc
    cam.rotation_euler = (target - loc).to_track_quat("-Z", "Y").to_euler()
    d.lens, d.shift_x = lens, -0.05               # décentré : le poste à droite, l'évier à gauche
    d.dof.use_dof = True
    d.dof.focus_distance = (Vector((0.18, 0.0, z + 0.075)) - loc).dot((target - loc).normalized())
    d.dof.aperture_fstop = 5.0
    d.dof.aperture_blades = 9
    bpy.context.scene.camera = cam


def main():
    opt = R.args()
    if "--out" not in sys.argv:
        opt["out"] = os.path.join(HERE, "compact_rendu_cuisine.png")
    if "--res" not in sys.argv:
        opt["res"] = "2400x1500"
    if "--ecran" not in sys.argv:
        opt["ecran"] = os.path.join(R.ROOT, "sim", "screenshots", "radio.png")
    bpy.ops.wm.read_factory_settings(use_empty=True)
    M = R.materials(opt["ecran"])
    tk = ((0.66, 0.46, 0.25), (0.54, 0.355, 0.185), (0.37, 0.225, 0.115))
    M.update(teck_dessus=wood("Teck_H", "X", 0, *tk), teck_dessous=wood("Teck_B", "X", 1, *tk),
             teck_cote_g=wood("Teck_G", "Z", 2, *tk), teck_cote_d=wood("Teck_D", "Z", 3, *tk))
    mats = {
        "marbre": marble("Marbre"), "email": glaze("Email"),
        "joint": bumpy(principled("Joint", srgb(0.74, 0.72, 0.67), rough=0.95), 300, 0.3, 0.0005),
        "blanc": principled("Peinture_blanche", srgb(0.90, 0.89, 0.86), rough=0.35),
        "peinture": bumpy(principled("Peinture_vert_sauge", srgb(0.36, 0.43, 0.37), rough=0.42), 220, 0.05, 0.0003),
        "caisson": principled("Caisson", srgb(0.10, 0.12, 0.10), rough=0.8),
        "laiton_brosse": principled("Laiton_brosse", srgb(0.79, 0.66, 0.41), rough=0.26, metal=1.0),
        "inox": principled("Inox_brosse", srgb(0.74, 0.74, 0.75), rough=0.28, metal=1.0),
        "chene": wood("Chene", "Z", 5, (0.78, 0.63, 0.44), (0.69, 0.53, 0.35), (0.55, 0.40, 0.25), rough=0.55),
        "noyer": wood("Noyer", "Z", 6, (0.47, 0.31, 0.18), (0.36, 0.22, 0.12), (0.23, 0.14, 0.07), rough=0.5),
        "hetre": wood("Hetre", "Z", 7, (0.84, 0.69, 0.50), (0.77, 0.61, 0.42), (0.66, 0.50, 0.33), rough=0.6),
        "gres_bleu": principled("Gres_bleu", srgb(0.20, 0.27, 0.34), rough=0.22, coat=0.5, coat_rough=0.08),
        "gres_blanc": bumpy(principled("Gres_blanc", srgb(0.84, 0.81, 0.74), rough=0.45), 60, 0.15, 0.0006),
        "gres_vert": principled("Gres_vert", srgb(0.80, 0.77, 0.70), rough=0.25, coat=0.4, coat_rough=0.1),
        "cafe": principled("Cafe", srgb(0.16, 0.08, 0.04), rough=0.08),
        "citron": bumpy(principled("Citron", srgb(0.97, 0.83, 0.14), rough=0.38, coat=0.15, coat_rough=0.25), 420, 0.35, 0.0008, 2.0),
        "terre_cuite": bumpy(principled("Terre_cuite", srgb(0.70, 0.42, 0.29), rough=0.85), 120, 0.2, 0.0005),
        "feuille": principled("Feuille", srgb(0.24, 0.42, 0.13), rough=0.42),
    }
    mats["citron"].node_tree.nodes["Principled BSDF"].inputs["Subsurface Weight"].default_value = 0.15
    mats["citron"].node_tree.nodes["Principled BSDF"].inputs["Subsurface Radius"].default_value = (0.006, 0.004, 0.001)
    mats["feuille"].node_tree.nodes["Principled BSDF"].inputs["Transmission Weight"].default_value = 0.12
    M["ecran_ui"].node_tree.nodes["Principled BSDF"].inputs["Emission Strength"].default_value = 2.2

    info = R.load_parts(opt["export"], M)
    R.add_screen(info, M)
    z = min(p["boite_m"][2] for p in info["pieces"])             # dessous des pieds = dessus du plan de travail
    counter(z, mats)
    tap(z, mats)
    wall_and_window(z, mats)
    tiles(z, mats)
    cabinets(z, mats)
    props(z, mats)
    lights(z)
    camera(z)
    R.render_setup(int(opt["samples"]), opt["res"])
    sc = bpy.context.scene
    sc.cycles.max_bounces = 10
    sc.cycles.sample_clamp_indirect = 8.0
    sc.view_settings.exposure = 0.0
    if opt["blend"]:
        bpy.ops.wm.save_as_mainfile(filepath=os.path.abspath(opt["blend"]))
    sc.render.filepath = os.path.abspath(opt["out"])
    bpy.ops.render.render(write_still=True)
    print("Rendu écrit :", opt["out"], flush=True)


if __name__ == "__main__":
    main()
