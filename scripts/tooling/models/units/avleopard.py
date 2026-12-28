# GeneralsX @feature dhaap 27/12/2026 Rebuilt model: USA Crusader tank (AVLeopard), own atlas + on-device bake.
"""Parametric description of the Crusader. Model space: x forward, z up, units = world units.

Shippable: this file holds only our own shapes, the names the engine expects and where on the player's original
sheet a few base colours are read. The mesh interface (pivots, materials) is measured from the player's file by
bake.py, which also bakes the textures; see README.md.
"""
import math

NAME = "avleopard"
BAKE = True
SHEET = "avleopardgx"          # own atlas (albedo; _nrm and _rma beside it). "av" keeps the engine's vehicle class
TRACK_SHEET = "avleopardgx_t"  # own tiling track sheet
TRACK_SOURCE = "nvtreads"      # the player's track texture: source of the track colours
FAR_SIZE = 0.02                # the far level of detail shows below this share of the screen area (~150 px long)
STATES = (
    {"output": "avleopard.w3d", "container": "AVLEOPARD", "original": "avleopard.w3d", "sheet": SHEET,
     "sha256": "19b6f7e7a16fee05d2d68c64d29bd8a36e77c2a57bdd78af1c07d819da68de64"},
    {"output": "avleopard_d.w3d", "container": "AVLEOPARD_D", "original": "avleopard_d.w3d", "sheet": SHEET + "_d",
     "sha256": "cad80f439ff6613d578d33c45a5d5e3b5b0ee0eaaa8e044450c9309573256a56",
     "textures": {"avleopard": "avleopard_d"}, "damaged": True, "track_sheet": TRACK_SHEET + "_d",
     "dent": (0.16, 3.6)},      # dents: amplitude (world units), height above which they start
)
# What the bake takes from the player's original sheet (u0, v0, u1, v1; v down): base colours of a few regions for
# faces that are real geometry now, and the markings, which are keyed out of the paint behind them.
WHEEL_ROW = (0.10, 0.905, 0.94, 0.985)
PLAIN = (0.71, 0.25, 0.80, 0.36)
DECALS = (("avleopard", (0.160, 0.482, 0.332, 0.620)),     # shield with the star, both turret cheeks
          ("avleopard", (0.185, 0.795, 0.305, 0.878)))     # chevron on the skirts
# louvres of the original sheet, drawn anew by the bake: (sheet, u0, v0, u1, v1, bars, dark share)
GRILLES = (("avleopard", 0.462, 0.200, 0.640, 0.318, 5, 0.55),     # turret vent
           ("avleopard", 0.727, 0.112, 0.972, 0.188, 14, 0.76),    # engine deck
           ("avleopard", 0.012, 0.672, 0.172, 0.778, 7, 0.5))      # louvre strip
PAINTS = {
    "tyre": {"rect": WHEEL_ROW, "pct": 14.0, "sheet": "avleopard", "mat": "rubber", "ao": 0.85, "gear": True},
    "well": {"rect": WHEEL_ROW, "pct": 10.0, "sheet": "avleopard", "mat": "dark", "gain": 1.5, "gear": True},
    "rim": {"rect": PLAIN, "pct": 45.0, "sheet": "avleopard", "mat": "paint", "gain": 0.58, "ao": 0.85, "gear": True},
    # team colour: the light grey of the original team-colour texture; kept clean so the player colour stays vivid
    "team": {"mat": "team", "pct": 75.0, "clean": True},
    "plate": {"mat": "paint", "keep": 0.35, "body": True},     # the part's own tone, flattened
    "fitting": {"rect": PLAIN, "pct": 30.0, "sheet": "avleopard", "mat": "paint", "gain": 0.8, "body": True},
    # gun barrel: the tone of the armour with a share of its own (the original paints it paler than the hull)
    "barrel": {"tone": "hull", "own": 0.6, "gain": 1.03, "body": True, "lines": True},
}

AXIS_Y = 0.3
ROAD_X = (-8.75, -5.35, -1.95, 1.45, 4.85, 8.25)   # road wheel axles
ROAD_Z, ROAD_R = 1.95, 1.5
IDLER = (12.1, 4.15, 1.15)                          # x, z, radius
SPROCKET = (-10.6, 4.2, 1.2)
TRACK_T = 0.45                                      # track thickness
Y0 = 0.075                                          # the original running gear sits a little off the centre line


def barrel_z(x):
    return 9.0 + 0.07 * (x - 18.9)


def hull2d(points):
    """Convex hull of 2D points, counter-clockwise, deterministic."""
    pts = sorted(set((round(x, 5), round(y, 5)) for x, y in points))

    def half(seq):
        out = []
        for p in seq:
            while len(out) >= 2 and (out[-1][0] - out[-2][0]) * (p[1] - out[-2][1]) - \
                    (out[-1][1] - out[-2][1]) * (p[0] - out[-2][0]) <= 1e-9:
                out.pop()
            out.append(p)
        return out[:-1]

    return half(pts) + half(pts[::-1])


def build(m):
    atlas_subs = ("CHASSIS", "TURRET", "BARREL01", "HOUSECOLOR02", "HOUSECOLOR03", "HOUSECOLOR04", "HOUSECOLOR05")
    for s in atlas_subs:
        m.tex_override[s] = SHEET + ".tga"
    for s in ("TREADSR01", "TREADSL01"):
        m.tex_override[s] = TRACK_SHEET + ".tga"

    # ---- hull -------------------------------------------------------------------------------------------------------
    m.sub("CHASSIS")
    W = 5.5
    # lower hull tub between the tracks
    m.prism([(-13.0, 1.9), (10.6, 1.9), (12.8, 4.45), (9.2, 5.35), (-15.2, 5.57)], "y", -W, W, 0.16,
            drop=("+z", "-z"), face_paint={"+y": "well", "-y": "well"})
    # upper hull: main deck with the glacis
    m.prism([(-9.0, 5.0), (12.8, 4.4), (9.25, 5.4), (8.1, 6.5), (-8.7, 6.5)], "y", -W, W, 0.2, drop=("-z",))
    # raised engine deck with its forward slope
    m.prism([(-14.5, 6.6), (-14.5, 7.37), (-10.5, 7.37), (-9.4, 6.9), (-9.4, 6.6)], "y", -4.6, 4.6, 0.16, drop=("-z",))
    for sy in (-1, 1):
        m.soot((-14.3, sy * 3.9, 7.37), 1.5, 0.45)      # exhaust outlets at the back of the engine deck

    def gz(x):
        return 4.94 - 0.2475 * (x - 10.85)
    # driver's hatch: a low plate on the right half of the glacis
    m.solid([(x, y, gz(x) + dz) for x in (9.15, 12.05) for y in (-3.95, -1.17) for dz in (-0.1, 0.26)], 0.08)
    # headlights on the glacis corners
    for sy in (-1, 1):
        m.lathe((12.05, sy * 4.75, gz(12.05) + 0.42), (12.6, sy * 4.75, gz(12.05) + 0.42),
                [(0.0, 0.36), (0.5, 0.36), (0.55, 0.3), (0.55, 0.0)], 8, cap0=False, cap1=False,
                paint=["fitting", "fitting", "rim"], detail=True)
        m.radial((12.6, sy * 4.75, gz(12.05) + 0.42), (1, 0, 0), [(0.0, -0.05), (0.22, -0.04), (0.3, 0.0)])
    # tow hooks, front and rear
    for sy in (-1, 1):
        m.box((12.0, sy * 3.5 - 0.22, 3.25), (12.75, sy * 3.5 + 0.22, 3.85), 0.0, paint="fitting", drop=("-x",),
              detail=True)
        m.box((-14.15, sy * 3.5 - 0.22, 2.6), (-13.45, sy * 3.5 + 0.22, 3.2), 0.0, paint="fitting", drop=("+x",),
              detail=True)
    # hull side plates beside the engine deck (the team-colour frame only shows on top and at the rear)
    for sy in (-1, 1):
        m.prism([(-15.2, 5.4), (-15.2, 6.98), (-8.6, 6.98), (-8.6, 5.4)], "y", min(sy * 5.36, sy * 5.52),
                max(sy * 5.36, sy * 5.52), 0.05)
    # ---- running gear (in the chassis mesh) -------------------------------------------------------------------------
    for sy in (1, -1):
        yo, yi = Y0 + sy * 8.66, Y0 + sy * 5.55
        inner, outer = ("-y", "+y") if sy > 0 else ("+y", "-y")
        # fender: top plate and the two sloped mudguards (three convex pieces)
        ya, yb = min(yi, yo + sy * 0.03), max(yi, yo + sy * 0.03)
        m.prism([(-11.3, 5.35), (-11.3, 5.7), (12.9, 5.7), (12.9, 5.35)], "y", ya, yb, 0.1, drop=("-z", inner))
        m.prism([(12.8, 5.35), (12.9, 5.7), (13.75, 4.7), (13.6, 4.45)], "y", ya, yb, 0.08,
                drop=(inner, "-x"), face_paint={outer: "plate"})
        m.prism([(-11.2, 5.35), (-11.3, 5.7), (-12.25, 4.75), (-12.1, 4.5)], "y", ya, yb, 0.08,
                drop=(inner, "+x"), face_paint={outer: "plate"})
        # side skirt: the painted skirt band of the original side
        m.prism([(-10.75, 5.36), (12.3, 5.36), (11.7, 3.3), (-10.5, 3.3)], "y", min(yo, yo - sy * 0.13),
                max(yo, yo - sy * 0.13), 0.06, drop=(inner, "+z"))
        # dark wall right behind the wheels: the side reads as one mass, nothing shows through
        m.new_part()
        y = Y0 + sy * 7.05
        wall = [(-9.3, y, 0.3), (9.7, y, 0.3), (12.3, y, 2.9), (12.4, y, 5.35), (-10.9, y, 5.35), (-11.2, y, 3.0)]
        if sy > 0:
            wall = wall[::-1]
        m.add_poly(wall, [(0, sy, 0)] * len(wall), (0, sy, 0), paint="well")
        # road wheels, idler and sprocket
        for x in ROAD_X:
            wheel(m, (x, Y0 + sy * 8.42, ROAD_Z), sy, ROAD_R, 14)
        wheel(m, (IDLER[0], Y0 + sy * 8.42, IDLER[1]), sy, IDLER[2], 12, "idler")
        wheel(m, (SPROCKET[0], Y0 + sy * 8.42, SPROCKET[1]), sy, SPROCKET[2], 12, "sprocket")
    # ---- tracks: a thick band round the wheels along the outline of the original side; links in the texture ----------
    ring = []
    for cx, cz, r in [(x, ROAD_Z, ROAD_R) for x in ROAD_X] + [IDLER, SPROCKET]:
        n = 8 if m.lod else 16
        for k in range(n):
            a = 2 * math.pi * k / n
            ring.append((cx + (r + TRACK_T) * math.cos(a), min(max(cz + (r + TRACK_T) * math.sin(a), 0.0), 5.3)))
    path = hull2d(ring)
    m.sub("TREADSR01").track(path, Y0 + 5.65, Y0 + 8.5, 0.2632, (0.07, 0.93), thick=TRACK_T + 0.1, sides=(False, True))
    m.sub("TREADSL01").track(path, Y0 - 8.5, Y0 - 5.65, 0.2632, (0.07, 0.93), thick=TRACK_T + 0.1, sides=(True, False))

    # ---- team colour: engine deck frame -----------------------------------------------------------------------------
    m.paint = "team"
    m.sub("HOUSECOLOR02")
    m.prism([(-15.26, 5.57), (-15.26, 6.94), (-8.65, 6.94), (-8.65, 6.3)], "y", -5.42, 5.42, 0.14, drop=("-z",))
    # panel lines of the frame (top) and of the rear plate
    for y in (-2.7, 0.0, 2.7):
        m.groove([(-15.2, y, 5.7), (-15.2, y, 6.94), (-14.5, y, 6.94)], 0.07)
    for sy in (-1, 1):
        m.groove([(-14.5, sy * 5.0, 6.94), (-8.7, sy * 5.0, 6.94)], 0.06, 0.7)
        m.bolts([(x, sy * 5.2, 6.94) for x in (-14.2, -12.3, -10.4, -9.0)], 0.08)
    m.bolts([(-15.26, y, 6.2) for y in (-4.6, -1.4, 1.4, 4.6)], 0.09)
    m.paint = "transfer"

    # ---- turret: convex pieces with flat sides, as the original outline ---------------------------------------------
    m.sub("TURRET")
    zb, zt = 6.85, 9.7
    B = 0.17
    # front and centre
    m.solid([(8.3, -2.8, zb), (8.3, 3.2, zb), (5.4, 5.6, zb), (-5.5, 5.6, zb), (-5.5, -5.3, zb), (5.6, -5.3, zb),
             (6.6, -2.5, zt), (6.6, 2.9, zt), (4.2, 4.9, zt), (-5.5, 4.9, zt), (-5.5, -4.5, zt), (4.44, -4.5, zt)],
            B, drop=("-z", "-x"))
    # wider left rear quarter
    m.solid([(1.6, 5.4, zb), (0.4, 7.0, zb), (-4.0, 7.0, zb), (-6.9, 4.8, zb), (-5.5, 3.0, zb), (1.6, 3.0, zb),
             (1.1, 4.8, zt), (0.0, 6.1, zt), (-4.5, 6.1, zt), (-7.1, 4.2, zt), (-5.5, 3.0, zt), (1.1, 3.0, zt)],
            B, drop=("-z", "-y"))
    # bustle: the rear overhang with its raised underside
    m.solid([(-5.3, -2.7, zb), (-5.3, 4.6, zb), (-8.4, -2.5, 8.0), (-8.4, 4.5, 8.0), (-8.4, -2.1, zt),
             (-8.4, 4.0, zt), (-5.3, -2.7, zt), (-5.3, 4.6, zt)], B, drop=("+x",))
    # turret ring
    m.lathe((0.5, 0.0, 6.5), (0.5, 0.0, 6.95), [(0, 5.2), (0.45, 5.2)], 20, cap0=False, cap1=False, paint="well",
            detail=True)
    # tall commander's block: the right rear quarter of the turret, full height
    m.solid([(-6.5, -4.2, zb), (-4.6, -6.6, zb), (1.0, -6.6, zb), (1.0, -0.3, zb), (-6.5, -0.3, zb),
             (-6.5, -3.2, 10.82), (-4.7, -5.3, 10.82), (-0.9, -5.3, 10.82), (-0.9, -0.3, 10.82),
             (-6.5, -0.3, 10.82)], B, drop=("-z",))
    # raised hatches where the original paints them: the pair on the commander's block and the round one
    m.box((-4.25, -4.95, 10.8), (-1.75, -1.45, 11.0), 0.07, drop=("-z",), sides="plate", detail=True)
    m.lathe((0.9, 3.4, 9.68), (0.9, 3.4, 9.94), [(0.0, 0.95), (0.18, 0.95), (0.26, 0.84), (0.26, 0.0)], 14,
            cap0=False, cap1=False, paint=["plate", "plate", "transfer"], detail=True)
    m.radial((0.9, 3.4, 9.94), (0, 0, 1), [(0.0, 0.0), (0.6, 0.0), (0.66, -0.04), (0.72, 0.0), (0.84, 0.0)])
    # vent box with a sloped back
    m.prism([(-0.3, 9.6), (1.3, 10.2), (5.9, 10.2), (5.9, 9.6)], "y", -1.25, 1.85, 0.12, drop=("-z",))
    # small roof boxes
    m.box((0.1, -3.6, 9.6), (2.0, -2.2, 10.05), 0.08, drop=("-z",), sides="plate", detail=True)
    m.box((-1.9, 3.0, 9.6), (-0.6, 4.6, 9.95), 0.07, drop=("-z",), sides="plate", detail=True)
    # stowage box lying across the left rear corner
    pts = []
    for t in (0.0, 1.0):
        cx, cy = -7.55 + 2.8 * t, 5.15 + 2.1 * t
        for w in (-0.45, 0.45):
            for z in (7.8, 9.5):
                pts.append((cx + 0.6 * w, cy - 0.8 * w - (0.4 if z > 8 else 0.0), z))
    m.solid(pts, 0.08)
    # smoke launchers on the front corners, lifting eyes on the roof, aerial at the back
    for sy in (-1, 1):
        for k in range(3):
            p0 = (3.6 - 0.72 * k, sy * 5.3 + (0.25 if sy > 0 else 0.0), 8.35)
            d = (0.5, sy * 0.62, 0.6)
            m.lathe(p0, (p0[0] + d[0] * 1.0, p0[1] + d[1] * 1.0, p0[2] + d[2] * 1.0),
                    [(0.0, 0.27), (1.0, 0.27), (1.0, 0.17), (0.75, 0.17)], 6, cap0=False, cap1=False, paint="fitting",
                    detail=True)
    for x, y in ((5.2, -3.3), (5.2, 3.7), (-4.9, 5.3)):
        m.box((x - 0.3, y - 0.12, 9.68), (x + 0.3, y + 0.12, 9.98), 0.0, paint="fitting", drop=("-z",), detail=True)
    m.lathe((-7.7, -1.4, 9.68), (-7.7, -1.4, 10.1), [(0.0, 0.2), (0.42, 0.2)], 6, cap0=False, paint="fitting", detail=True)
    m.lathe((-7.7, -1.4, 10.1), (-7.7, -1.4, 14.6), [(0.0, 0.055), (4.5, 0.035)], 4, cap0=False, paint="fitting", detail=True)
    # team colour box on the roof and the mantlet
    m.paint = "team"
    m.sub("HOUSECOLOR03")
    m.prism([(-2.45, 9.5), (-2.2, 10.62), (-6.4, 10.55), (-7.4, 9.5)], "y", 0.7, 2.8, 0.14, drop=("-z",))
    m.groove([(-2.2, 0.7, 10.6), (-2.2, 2.8, 10.6)], 0.05, 0.6)
    for x in (-3.6, -5.0):
        m.groove([(x, 0.7, 9.6), (x, 0.7, 10.6), (x, 2.8, 10.6), (x, 2.8, 9.6)], 0.06)
    m.bolts([(x, y, 10.6) for x in (-2.7, -4.3, -5.9) for y in (1.0, 2.5)], 0.07)
    m.sub("HOUSECOLOR04")
    m.prism([(6.3, 6.85), (8.65, 6.85), (8.65, 8.0), (7.4, 9.4), (6.3, 9.4)], "y", -1.78, 2.16, 0.14,
            drop=("-z", "-x"))
    m.bolts([(8.65, y, z) for y in (-1.45, 1.85) for z in (7.15, 7.75)], 0.08)
    m.paint = "transfer"

    # ---- gun --------------------------------------------------------------------------------------------------------
    m.sub("BARREL01")
    x0, x1 = 6.7, 25.4
    p0 = (x0, AXIS_Y, barrel_z(x0))
    p1 = (x1, AXIS_Y, barrel_z(x1))
    k = math.hypot(1.0, 0.07)
    prof = [(0.0, 1.2), (1.6, 1.2), (1.75, 1.12), (5.3, 1.12), (5.5, 1.0), (5.65, 0.76), (11.6, 0.74), (11.7, 0.84),
            (12.4, 0.84), (12.5, 0.73), (18.1, 0.71), (18.2, 0.79), (18.72, 0.79)]
    m.lathe(p0, p1, [(t * k, r) for t, r in prof], 12, cap0=False, cap1=False, far=6, paint="barrel")
    m.paint = "team"
    m.sub("HOUSECOLOR05")
    q0 = (25.3, AXIS_Y, barrel_z(25.3))
    q1 = (29.1, AXIS_Y, barrel_z(29.1))
    # the muzzle end: one solid team-colour piece of the original's extent (25.3 .. 29.1)
    m.lathe(q0, q1, [(0.0, 0.84), (0.18, 0.96), (3.55, 0.90), (3.81, 0.78), (3.81, 0.5), (3.0, 0.5)], 12,
            cap0=False, cap1=False, far=6)
    m.paint = "transfer"
    # ---- muzzle flash cards -----------------------------------------------------------------------------------------
    m.quads_from_reference("TURRETFX01")


def wheel(m, c, sy, r, segs, kind="road"):
    """Wheel: axis along y, outer face toward sy. Hub cap, dished disc, rim lip and rubber tyre are geometry on the
    full model; the far level is a flat disc with the same texels."""
    width = 1.25
    p1 = (c[0], c[1] - sy * width, c[2])
    prof = [(-0.09, 0.0), (-0.09, r * 0.17), (0.13, r * 0.30), (0.13, r * 0.52), (0.0, r * 0.64), (0.0, r * 0.72),
            (0.08, r * 0.745), (0.02, r * 0.94), (0.12, r), (width, r)]
    m.lathe(c, p1, prof, segs, cap0=False, cap1=False,
            paint=["rim"] * 5 + ["tyre"] * 4, charts=[("d", 0)] * 5 + [("d", 1)] * 2 + [("c", 2)] * 2,
            far=max(segs // 2, 6), far_profile=[(0.0, 0.0), (0.0, r * 0.72), (0.0, r * 0.94), (0.1, r)],
            far_paint=["rim", "tyre", "tyre"], far_charts=[("d", 0), ("d", 1), ("c", 2)])
    # tint by radius: darker in the dish, lighter on the rim lip (no height: the shape is geometry)
    m.radial(c, (0, 1, 0), [(0.0, 0.0, 1.05), (r * 0.17, 0.0, 1.05), (r * 0.30, 0.0, 0.72), (r * 0.52, 0.0, 0.78),
                            (r * 0.64, 0.0, 1.12), (r * 0.72, 0.0, 1.18), (r * 0.75, 0.0, 1.0), (r * 2, 0.0, 1.0)])

    def ring(rad, count, phase=0.0):
        return [(c[0] + math.cos(2 * math.pi * (k + phase) / count) * rad, c[1], c[2] +
                 math.sin(2 * math.pi * (k + phase) / count) * rad) for k in range(count)]
    m.bolts(ring(r * 0.11, 5), 0.05, 1.0, local=True)                      # hub nuts
    if kind == "road":
        m.bolts(ring(r * 0.41, 10), 0.07, 1.0, local=True)                 # wheel bolts in the dish
    elif kind == "idler":
        for p in ring(r * 0.41, 6):                                        # lightening holes
            m.groove([p, p], 0.2, 1.6, local=True)
    else:
        for a, b in zip(ring(r * 0.34, 9), ring(r * 0.60, 9)):             # spokes of the drive sprocket
            m.groove([a, b], 0.09, 1.4, local=True)
