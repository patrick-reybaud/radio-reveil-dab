#!/usr/bin/env python3
"""Routage du shield : pistes de signal par recherche de chemin sur grille, masse par plans.

À lancer avec le Python de KiCad, après gen_pcb.py :
  <python de KiCad> route_pcb.py <dossier du projet>

Principe :
  - les pistes de puissance posées par gen_pcb.py sont gardées telles quelles ;
  - chaque liaison restante est cherchée sur une grille de 0,2 mm, deux couches, en gardant
    l'isolement voulu autour du cuivre des autres réseaux (plus court chemin, Dijkstra) ;
  - un changement de couche coûte cher : une piste ne passe dessous que pour en croiser une autre.
    Les broches traversantes (barrettes, J5) changent de couche sans via ;
  - plusieurs ordres de routage sont essayés, et celui qui demande le moins de vias est gardé ;
  - chaque pastille de masse montée en surface reçoit une traversée vers ce plan ;
  - deux plans de masse (dessus et dessous) sont remplis par KiCad.
Le résultat est contrôlé par le DRC de KiCad (check_pcb.py), pas par ce script.
"""
import heapq, math, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import numpy as np
import pcbnew
import gen_pcb as GP

G = 0.2                                  # pas de la grille, mm
CLEAR = 0.30                             # isolement gardé partout (classe la plus exigeante)
SLACK = 0.06
EDGE = 0.5                               # cuivre à 0,5 mm du bord au moins
W_SIG, W_GND, W_PWR = 0.3, 0.5, 0.6
VIA_D, VIA_DRILL = 0.8, 0.4
HOLE_GAP = 0.5                           # entre deux perçages
COST_B = 1.25                            # coût relatif d'un pas sur le dessous
COST_VIA = 90.0                          # un changement de couche coûte autant que 18 mm de détour : il n'est pris que s'il le faut
TRIES = 16                               # ordres de routage essayés ; on garde celui qui demande le moins de vias
COST_TURN = 0.4

U0, V0 = GP.U_MIN, GP.V_MIN
NX = int(round((GP.U_MAX - GP.U_MIN) / G)) + 1
NY = int(round((GP.V_MAX - GP.V_MIN) / G)) + 1
XS = U0 + np.arange(NX) * G
YS = V0 + np.arange(NY) * G
F, B = 0, 1
mm = pcbnew.FromMM


def cell(u, v):
    return (int(round((u - U0) / G)), int(round((v - V0) / G)))


def center(ix, iy):
    return (round(U0 + ix * G, 4), round(V0 + iy * G, 4))


# ------------------------------------------------------------------ formes de cuivre

class Shape:
    __slots__ = ("kind", "p", "layers", "net", "item", "tht", "smd_pad")

    def __init__(self, kind, p, layers, net, item=None, tht=False, smd_pad=False):
        self.kind, self.p, self.layers, self.net, self.item, self.tht, self.smd_pad = kind, p, layers, net, item, tht, smd_pad

    def bbox(self, m):
        k, p = self.kind, self.p
        if k == "rect":
            cx, cy, w, h = p
            return (cx - w / 2 - m, cy - h / 2 - m, cx + w / 2 + m, cy + h / 2 + m)
        if k == "circ":
            cx, cy, r = p
            return (cx - r - m, cy - r - m, cx + r + m, cy + r + m)
        x1, y1, x2, y2, w = p
        return (min(x1, x2) - w / 2 - m, min(y1, y2) - w / 2 - m, max(x1, x2) + w / 2 + m, max(y1, y2) + w / 2 + m)

    def dist(self, X, Y):
        """Distance (mm) du point au bord de la forme ; négative ou nulle à l'intérieur."""
        k, p = self.kind, self.p
        if k == "rect":
            cx, cy, w, h = p
            dx = np.abs(X - cx) - w / 2
            dy = np.abs(Y - cy) - h / 2
            return np.where((dx <= 0) & (dy <= 0), np.maximum(dx, dy), np.hypot(np.maximum(dx, 0), np.maximum(dy, 0)))
        if k == "circ":
            cx, cy, r = p
            return np.hypot(X - cx, Y - cy) - r
        x1, y1, x2, y2, w = p
        vx, vy = x2 - x1, y2 - y1
        L2 = vx * vx + vy * vy
        if L2 == 0:
            return np.hypot(X - x1, Y - y1) - w / 2
        t = np.clip(((X - x1) * vx + (Y - y1) * vy) / L2, 0, 1)
        return np.hypot(X - (x1 + t * vx), Y - (y1 + t * vy)) - w / 2

    def dist_pt(self, x, y):
        return float(self.dist(np.array([x]), np.array([y]))[0])


def window(bb):
    x0, y0, x1, y1 = bb
    i0 = max(0, int(math.floor((x0 - U0) / G))); i1 = min(NX - 1, int(math.ceil((x1 - U0) / G)))
    j0 = max(0, int(math.floor((y0 - V0) / G))); j1 = min(NY - 1, int(math.ceil((y1 - V0) / G)))
    if i1 < i0 or j1 < j0:
        return None
    return i0, i1, j0, j1


def mask_of(sh, margin):
    """(fenêtre, masque booléen) des cellules à moins de `margin` de la forme."""
    w = window(sh.bbox(margin))
    if w is None:
        return None, None
    i0, i1, j0, j1 = w
    X, Y = np.meshgrid(XS[i0:i1 + 1], YS[j0:j1 + 1])
    return w, sh.dist(X, Y) <= margin


class Maps:
    """owner[couche][j, i] : 0 libre, n > 0 réservé au réseau n, -1 interdit, -2 disputé entre deux réseaux."""

    def __init__(self, shapes, half_w):
        self.margin = half_w + CLEAR + SLACK
        self.owner = np.zeros((2, NY, NX), dtype=np.int32)
        X, Y = np.meshgrid(XS, YS)
        m = EDGE + half_w
        ok = (X >= GP.U_MIN + m) & (X <= GP.U_MAX - m) & (Y >= GP.V_MIN + m) & (Y <= GP.V_MAX - m)
        ok &= ~((X > GP.NOTCH_U - m) & (Y > GP.NOTCH_V0 - m) & (Y < GP.NOTCH_V1 + m))
        self.owner[:, ~ok] = -1
        for sh in shapes:
            self.add(sh)

    def add(self, sh):
        w, msk = mask_of(sh, self.margin)
        if w is None:
            return
        i0, i1, j0, j1 = w
        for L in (F, B):
            if not sh.layers[L]:
                continue
            o = self.owner[L, j0:j1 + 1, i0:i1 + 1]
            free = msk & (o == 0)
            other = msk & (o > 0) & (o != sh.net)
            o[free] = sh.net
            o[other] = -2


def dilate(mask, r_cells):
    out = mask.copy()
    r2 = r_cells * r_cells + 1e-9
    k = int(math.ceil(r_cells))
    for dj in range(-k, k + 1):
        for di in range(-k, k + 1):
            if (di or dj) and di * di + dj * dj <= r2:
                sh = np.zeros_like(mask)
                ys = slice(max(0, dj), NY + min(0, dj)); yd = slice(max(0, -dj), NY + min(0, -dj))
                xs = slice(max(0, di), NX + min(0, di)); xd = slice(max(0, -di), NX + min(0, -di))
                sh[yd, xd] = mask[ys, xs]
                out |= sh
    return out


# ------------------------------------------------------------------ lecture de la carte

def uv(pt):
    return (pcbnew.ToMM(pt.x) - GP.X0, pcbnew.ToMM(pt.y) - GP.Y0)


def read_board(board):
    shapes, holes = [], []
    netcode = {}
    for fp in board.GetFootprints():
        for pad in fp.Pads():
            name = pad.GetNetname()
            n = netcode.setdefault(name, len(netcode) + 1) if name else 10000 + len(shapes)
            bb = pad.GetBoundingBox()
            cx, cy = uv(pad.GetPosition())
            w, h = pcbnew.ToMM(bb.GetWidth()), pcbnew.ToMM(bb.GetHeight())
            tht = pad.GetAttribute() == pcbnew.PAD_ATTRIB_PTH
            ls = pad.GetLayerSet()
            layers = (ls.Contains(pcbnew.F_Cu), ls.Contains(pcbnew.B_Cu))
            if pad.GetShape() == pcbnew.PAD_SHAPE_CIRCLE:
                sh = Shape("circ", (cx, cy, w / 2), layers, n, ("pad", fp.GetReference(), pad.GetNumber()), tht, not tht)
            else:
                sh = Shape("rect", (cx, cy, w, h), layers, n, ("pad", fp.GetReference(), pad.GetNumber()), tht, not tht)
            shapes.append(sh)
            if tht:
                holes.append((cx, cy, pcbnew.ToMM(pad.GetDrillSize().x) / 2))
    for t in board.GetTracks():
        n = netcode.setdefault(t.GetNetname(), len(netcode) + 1)
        if t.GetClass() == "PCB_VIA":
            cx, cy = uv(t.GetPosition())
            shapes.append(Shape("circ", (cx, cy, pcbnew.ToMM(t.GetWidth(pcbnew.F_Cu)) / 2), (True, True), n, ("via",), True))
            holes.append((cx, cy, pcbnew.ToMM(t.GetDrill()) / 2))
        else:
            a, b = uv(t.GetStart()), uv(t.GetEnd())
            L = t.GetLayer()
            shapes.append(Shape("seg", (a[0], a[1], b[0], b[1], pcbnew.ToMM(t.GetWidth())), (L == pcbnew.F_Cu, L == pcbnew.B_Cu), n, ("track",)))
    return shapes, holes, netcode


# ------------------------------------------------------------------ connexité d'un réseau

def anchors(sh):
    if sh.kind == "seg":
        x1, y1, x2, y2, w = sh.p
        return [(x1, y1), (x2, y2)]
    return [(sh.p[0], sh.p[1])]


def touching(a, b):
    if not ((a.layers[F] and b.layers[F]) or (a.layers[B] and b.layers[B])):
        return False
    tol = 0.02
    return any(b.dist_pt(x, y) <= tol for x, y in anchors(a)) or any(a.dist_pt(x, y) <= tol for x, y in anchors(b))


def components(items):
    parent = list(range(len(items)))

    def find(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i
    for i in range(len(items)):
        for j in range(i + 1, len(items)):
            if find(i) != find(j) and touching(items[i], items[j]):
                parent[find(i)] = find(j)
    groups = {}
    for i in range(len(items)):
        groups.setdefault(find(i), []).append(items[i])
    return list(groups.values())


# ------------------------------------------------------------------ recherche de chemin

NB = [(1, 0, 1.0), (-1, 0, 1.0), (0, 1, 1.0), (0, -1, 1.0), (1, 1, 1.4142), (1, -1, 1.4142), (-1, 1, 1.4142), (-1, -1, 1.4142)]


def search(maps, net, src, dst, via_ok, switch_ok, layers_allowed=(True, True), cost_b=COST_B, max_cost=None):
    """Plus court chemin de l'ensemble de cellules src à l'ensemble dst. Cellules : (couche, j, i)."""
    own = maps.owner
    passable = (own == 0) | (own == net)
    dist = {}
    prev = {}
    pq = []
    for s in src:
        if passable[s]:
            dist[s] = 0.0
            heapq.heappush(pq, (0.0, s, (0, 0)))
    dstset = dst
    while pq:
        d, s, dirn = heapq.heappop(pq)
        if d > dist.get(s, 1e18):
            continue
        if s in dstset:
            path = [s]
            while s in prev:
                s = prev[s]
                path.append(s)
            return path[::-1], d
        if max_cost is not None and d > max_cost:
            return None, None
        L, j, i = s
        mult = cost_b if L == B else 1.0
        for di, dj, c in NB:
            ni, nj = i + di, j + dj
            if ni < 0 or nj < 0 or ni >= NX or nj >= NY:
                continue
            if not passable[L, nj, ni]:
                continue
            if di and dj and not (passable[L, j, ni] and passable[L, nj, i]):
                continue
            nd = d + c * mult + (COST_TURN if dirn != (di, dj) and dirn != (0, 0) else 0.0)
            t = (L, nj, ni)
            if nd < dist.get(t, 1e18):
                dist[t] = nd
                prev[t] = s
                heapq.heappush(pq, (nd, t, (di, dj)))
        oL = 1 - L
        if layers_allowed[oL] and passable[oL, j, i]:
            if switch_ok[j, i]:
                nd = d + 0.5
            elif via_ok[j, i]:
                nd = d + COST_VIA
            else:
                nd = None
            if nd is not None:
                t = (oL, j, i)
                if nd < dist.get(t, 1e18):
                    dist[t] = nd
                    prev[t] = s
                    heapq.heappush(pq, (nd, t, (0, 0)))
    return None, None


def simplify(pts):
    out = [pts[0]]
    for a, b, c in zip(pts, pts[1:], pts[2:]):
        if (b[0] - a[0]) * (c[1] - b[1]) - (b[1] - a[1]) * (c[0] - b[0]) != 0:
            out.append(b)
    out.append(pts[-1])
    return out


# ------------------------------------------------------------------ routeur

class Router:
    def __init__(self, board):
        self.board = board
        self.shapes, self.holes, self.netcode = read_board(board)
        self.netinfo = {n: board.FindNet(n) for n in self.netcode}
        self.added = 0
        self.vias = 0
        self.failed = []
        self._maps = {}

    def maps(self, half_w):
        key = round(half_w, 3)
        if key not in self._maps:
            self._maps[key] = Maps(self.shapes, half_w)
        return self._maps[key]

    def add_shape(self, sh):
        self.shapes.append(sh)
        for m in self._maps.values():
            m.add(sh)

    def cells_of(self, items, m, net, layers=(True, True)):
        out = set()
        own = m.owner
        for sh in items:
            w, msk = mask_of(sh, 0.0)
            if w is None:
                continue
            i0, i1, j0, j1 = w
            js, is_ = np.nonzero(msk)
            for L in (F, B):
                if sh.layers[L] and layers[L]:
                    for j, i in zip(js, is_):
                        c = (L, int(j) + j0, int(i) + i0)
                        if own[c] == 0 or own[c] == net:
                            out.add(c)
            if not len(js):          # forme plus petite qu'une cellule : la cellule la plus proche de son centre
                ax, ay = anchors(sh)[0]
                i, j = cell(ax, ay)
                for L in (F, B):
                    if sh.layers[L] and layers[L] and (own[L, j, i] == 0 or own[L, j, i] == net):
                        out.add((L, j, i))
        return out

    def via_maps(self, m, net):
        own = m.owner
        blocked = ~((own == 0) | (own == net))
        r_extra = (VIA_D / 2 - (m.margin - CLEAR - SLACK)) / G        # la pastille de via dépasse la demi-piste
        bad = dilate(blocked[F], max(r_extra, 0) + 0.5) | dilate(blocked[B], max(r_extra, 0) + 0.5)
        # pas de via sur une pastille CMS, ni trop près d'un autre perçage
        X, Y = np.meshgrid(XS, YS)
        for sh in self.shapes:
            if sh.smd_pad:
                w, msk = mask_of(sh, VIA_D / 2 + 0.05)
                if w:
                    i0, i1, j0, j1 = w
                    bad[j0:j1 + 1, i0:i1 + 1] |= msk
        for hx, hy, hr in self.holes:
            sh = Shape("circ", (hx, hy, hr), (True, True), 0)
            w, msk = mask_of(sh, HOLE_GAP + VIA_DRILL / 2 + 0.05)
            if w:
                i0, i1, j0, j1 = w
                bad[j0:j1 + 1, i0:i1 + 1] |= msk
        via_ok = ~bad
        switch = np.zeros((NY, NX), dtype=bool)
        for sh in self.shapes:
            if sh.net == net and sh.tht:
                w, msk = mask_of(sh, -0.25)          # bien à l'intérieur de la pastille traversante
                if w:
                    i0, i1, j0, j1 = w
                    switch[j0:j1 + 1, i0:i1 + 1] |= msk
                ax, ay = anchors(sh)[0]
                i, j = cell(ax, ay)
                switch[j, i] = True
        return via_ok, switch

    def lay(self, path, net, width, end_items=()):
        """Pose les pistes et les vias d'un chemin de cellules."""
        ni = self.netinfo[[k for k, v in self.netcode.items() if v == net][0]]
        runs, cur = [], [path[0]]
        for a, b in zip(path, path[1:]):
            if a[0] != b[0]:
                runs.append(cur)
                cx, cy = center(a[2], a[1])
                if not self.is_switch(a, net):
                    v = pcbnew.PCB_VIA(self.board)
                    v.SetPosition(GP.P(cx, cy)); v.SetWidth(pcbnew.F_Cu, mm(VIA_D)); v.SetDrill(mm(VIA_DRILL))
                    v.SetViaType(pcbnew.VIATYPE_THROUGH); v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu); v.SetNet(ni)
                    self.board.Add(v)
                    self.add_shape(Shape("circ", (cx, cy, VIA_D / 2), (True, True), net, ("via",), True))
                    self.holes.append((cx, cy, VIA_DRILL / 2))
                    self.vias += 1
                cur = [b]
            else:
                cur.append(b)
        runs.append(cur)
        for run in runs:
            if len(run) < 2:
                continue
            L = run[0][0]
            pts = simplify([center(c[2], c[1]) for c in run])
            for a, b in zip(pts, pts[1:]):
                t = pcbnew.PCB_TRACK(self.board)
                t.SetStart(GP.P(*a)); t.SetEnd(GP.P(*b)); t.SetWidth(mm(width)); t.SetLayer(pcbnew.F_Cu if L == F else pcbnew.B_Cu); t.SetNet(ni)
                self.board.Add(t)
                self.add_shape(Shape("seg", (a[0], a[1], b[0], b[1], width), (L == F, L == B), net, ("track",)))
                self.added += 1
        # raccord des deux bouts au centre des pastilles touchées (dans leur cuivre)
        for c in (path[0], path[-1]):
            px, py = center(c[2], c[1])
            for sh in self.shapes:
                if sh.net == net and sh.item and sh.item[0] == "pad" and sh.layers[c[0]] and sh.dist_pt(px, py) <= 0:
                    ax, ay = anchors(sh)[0]
                    if abs(ax - px) + abs(ay - py) > 1e-6:
                        t = pcbnew.PCB_TRACK(self.board)
                        t.SetStart(GP.P(px, py)); t.SetEnd(GP.P(ax, ay)); t.SetWidth(mm(min(width, 0.3))); t.SetLayer(pcbnew.F_Cu if c[0] == F else pcbnew.B_Cu); t.SetNet(ni)
                        self.board.Add(t)
                        self.add_shape(Shape("seg", (px, py, ax, ay, min(width, 0.3)), (c[0] == F, c[0] == B), net, ("track",)))
                    break

    def is_switch(self, c, net):
        px, py = center(c[2], c[1])
        return any(sh.net == net and sh.tht and sh.dist_pt(px, py) <= 0 for sh in self.shapes)

    def route_net(self, name, width, cost_b=COST_B):
        net = self.netcode[name]
        m = self.maps(width / 2)
        guard = 0
        while guard < 40:
            guard += 1
            items = [s for s in self.shapes if s.net == net]
            comps = components(items)
            if len(comps) <= 1:
                return True
            comps.sort(key=lambda c: -len(c))
            via_ok, switch = self.via_maps(m, net)
            src = self.cells_of(comps[0], m, net)
            dst = set()
            for c in comps[1:]:
                dst |= self.cells_of(c, m, net)
            if not src or not dst:
                self.failed.append((name, "pastille inaccessible"))
                return False
            path, cost = search(m, net, src, dst, via_ok, switch, cost_b=cost_b)
            if path is None:
                self.failed.append((name, "pas de chemin"))
                return False
            self.lay(path, net, width)
        return False

    def ground_vias(self, name="GND"):
        """Relie chaque pastille de masse CMS à une traversée (ou à une pastille traversante de masse voisine)."""
        net = self.netcode[name]
        m = self.maps(W_GND / 2)
        pads = [s for s in self.shapes if s.net == net and s.smd_pad]
        for sh in pads:
            via_ok, switch = self.via_maps(m, net)
            src = self.cells_of([sh], m, net, layers=(True, False))
            dst = set()
            X = np.argwhere(via_ok & ((m.owner[F] == 0) | (m.owner[F] == net)) & ((m.owner[B] == 0) | (m.owner[B] == net)))
            cx, cy = sh.p[0], sh.p[1]
            i0, j0 = cell(cx, cy)
            for j, i in X:
                if abs(int(i) - i0) <= 30 and abs(int(j) - j0) <= 30:
                    dst.add((B, int(j), int(i)))
            for o in self.shapes:
                if o.net == net and o.tht:
                    dst |= self.cells_of([o], m, net, layers=(True, False))
            path, cost = search(m, net, src, dst, via_ok, switch, cost_b=1.0, max_cost=120)
            if path is None:
                self.failed.append((name, "masse de %s.%s" % (sh.item[1], sh.item[2])))
                continue
            self.lay(path, net, W_GND)


def stitch(r, step=6.0, name="GND"):
    """Traversées de couture : relient le plan du dessus à celui du dessous là où les deux faces sont libres."""
    net = r.netcode[name]
    m = r.maps(W_GND / 2)
    ni = r.netinfo[name]
    n = 0
    v = GP.V_MIN + 3.0
    while v < GP.V_MAX - 2.0:
        u = GP.U_MIN + 3.0
        while u < GP.U_MAX - 2.0:
            i, j = cell(u, v)
            via_ok, _ = r.via_maps(m, net)
            own = m.owner
            if via_ok[j, i] and own[F, j, i] in (0, net) and own[B, j, i] in (0, net):
                cx, cy = center(i, j)
                via = pcbnew.PCB_VIA(r.board)
                via.SetPosition(GP.P(cx, cy)); via.SetWidth(pcbnew.F_Cu, mm(VIA_D)); via.SetDrill(mm(VIA_DRILL))
                via.SetViaType(pcbnew.VIATYPE_THROUGH); via.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu); via.SetNet(ni)
                r.board.Add(via)
                r.add_shape(Shape("circ", (cx, cy, VIA_D / 2), (True, True), net, ("via",), True))
                r.holes.append((cx, cy, VIA_DRILL / 2))
                n += 1
            u += step
        v += step
    return n


def add_zone(board, netinfo, layer, clearance=0.3):
    z = pcbnew.ZONE(board)
    z.SetLayer(layer)
    z.SetNet(netinfo)
    o = z.Outline()
    o.NewOutline()
    for u, v in ((GP.U_MIN, GP.V_MIN), (GP.U_MAX, GP.V_MIN), (GP.U_MAX, GP.V_MAX), (GP.U_MIN, GP.V_MAX)):
        p = GP.P(u, v)
        o.Append(p.x, p.y)
    z.SetLocalClearance(mm(clearance))
    z.SetMinThickness(mm(0.25))
    z.SetThermalReliefGap(mm(0.4))
    z.SetThermalReliefSpokeWidth(mm(0.8))
    z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL)
    z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
    z.SetAssignedPriority(0)
    board.Add(z)
    return z


POWER_NETS = ("+12V", "/+12V_AMP", "+5V", "/+3V3_ESP", "/VREG_IN")


def route_signals(path, order=None):
    """Charge la carte et route les réseaux de signal dans l'ordre donné (par défaut : les plus courts d'abord)."""
    board = pcbnew.LoadBoard(path)
    r = Router(board)
    names = [n for n in r.netcode if n and n != "GND" and not n.startswith("unconnected-")]
    for n in POWER_NETS:      # restes des réseaux de puissance (points de test), en piste de 0,6 mm
        if n in r.netcode:
            r.route_net(n, W_PWR, cost_b=1.6)
    r.vias_power = r.vias

    def span(n):
        pts = [anchors(s)[0] for s in r.shapes if s.net == r.netcode[n] and s.item and s.item[0] == "pad"]
        return max(p[0] for p in pts) - min(p[0] for p in pts) + max(p[1] for p in pts) - min(p[1] for p in pts)
    signals = sorted([n for n in names if n not in POWER_NETS], key=span)
    for n in (order or signals):
        r.route_net(n, W_SIG)
    return board, r, signals


def main(d):
    import random
    path = os.path.join(d, GP.NAME + ".kicad_pcb")
    # 1. signaux : on essaie plusieurs ordres et on garde celui qui demande le moins de changements de couche
    board, r, signals = route_signals(path)
    best = (len(r.failed), r.vias, r.added, None)
    rnd = random.Random(1975)
    for k in range(TRIES - 1):
        order = signals[:]
        rnd.shuffle(order)
        _, rr, _ = route_signals(path, order)
        score = (len(rr.failed), rr.vias, rr.added, order)
        if score[:3] < best[:3]:
            best = score
        if best[0] == 0 and best[1] <= rr.vias_power + 6:
            break
    if best[3] is not None:
        board, r, _ = route_signals(path, best[3])
    nsig = r.vias
    # 2. masse : traversées, puis plans
    r.ground_vias()
    nst = stitch(r, step=8.0)
    # broches de masse de J5, serrées entre leurs voisines : liaison pleine au plan
    for fp in board.GetFootprints():
        if fp.GetReference() == "J5":
            for pad in fp.Pads():
                if pad.GetNetname() == "GND":
                    pad.SetLocalZoneConnection(pcbnew.ZONE_CONNECTION_FULL)
    gnd = board.FindNet("GND")
    zones = [add_zone(board, gnd, pcbnew.B_Cu), add_zone(board, gnd, pcbnew.F_Cu)]
    filler = pcbnew.ZONE_FILLER(board)
    filler.Fill(board.Zones())
    pcbnew.SaveBoard(path, board)
    print("routage : %d segments ; vias : %d sur les signaux, %d pour la masse des composants, %d de couture ; échecs : %s"
          % (r.added, nsig, r.vias - nsig, nst, r.failed or "aucun"))


if __name__ == "__main__":
    main(sys.argv[1])
