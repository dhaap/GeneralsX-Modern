# GeneralsX @feature dhaap 27/12/2026 Rebuilt model: GLA Scorpion tank (UVLiteTank, Zero Hour version).
"""Parametric description of the Scorpion with its upgrade parts (bigger turret, rocket racks).
Model space: x forward, z up, units = world units."""

REF = "uvlitetank.ref.json"
OUTPUTS = (("uvlitetank.w3d", "UVLITETANK", {}),
           ("uvlitetank_d.w3d", "UVLITETANK_D", {"uvlitetank.tga": "uvlitetank_d.tga"}))

METAL = ("rect", 0.008, 0.84, 0.05, 0.97)     # bare grey steel
DARK = ("rect", 0.43, 0.29, 0.57, 0.305)      # black slot
PLATE = ("rect", 0.26, 0.42, 0.39, 0.47)      # plain sand-coloured plate


def build(m):
    m.sub("CHASSIS")
    W = 5.62
    # ---- hull -------------------------------------------------------------------------------------------------------
    # lower tub with the stepped rear deck and the two-part glacis
    m.prism([(-12.0, 2.75), (-4.2, 1.9), (-4.2, 5.5), (-12.0, 5.5)], "y", -W, W, 0.12)
    m.prism([(-4.3, 1.9), (8.0, 1.9), (10.4, 2.6), (11.2, 4.35), (8.0, 6.5), (5.15, 7.5), (-4.3, 7.5)], "y", -W, W, 0.12)
    # casemate with sloped sides
    m.solid([(-4.2, -5.7, 7.05), (-4.2, 5.7, 7.05), (5.2, -4.6, 7.4), (5.2, 4.6, 7.4), (4.6, -5.7, 7.05),
             (4.6, 5.7, 7.05), (-3.6, -4.1, 9.62), (-3.6, 4.1, 9.62), (3.5, -2.5, 9.62), (3.5, 2.5, 9.62),
             (2.4, -4.1, 9.62), (2.4, 4.1, 9.62)], 0.14)
    # engine box on the rear deck with a chamfered roof
    m.solid([(x, y, z) for x in (-11.6, -3.9) for y in (-3.9, 3.0) for z in (5.4, 7.1)] +
            [(-10.7, -2.75, 8.3), (-10.7, 1.75, 8.3), (-3.9, -2.75, 8.3), (-3.9, 1.75, 8.3)], 0.12)
    # louvre box (left rear) with slats
    m.box((-10.4, 2.5, 5.4), (-5.4, 4.9, 6.7), 0.1)
    # exhaust stacks
    for y in (2.55, 4.25):
        m.lathe((-13.25, y, 3.0), (-13.25, y, 6.8), [(0, 0.0), (0.0, 0.78), (3.6, 0.78), (3.8, 0.6), (3.8, 0.0)], 10,
                cap0=False, cap1=False)
        m.lathe((-13.25, y, 6.8), (-13.6, y, 9.3), [(0, 0.42), (2.5, 0.42), (2.5, 0.3), (1.6, 0.3)], 8,
                cap0=False, cap1=False)
    m.box((-12.5, 1.6, 3.3), (-11.9, 5.2, 4.3), 0.08, uv=PLATE)
    # front frame: bumper beam, shelf, three spiked posts and the upper crossbar
    m.box((8.2, -2.6, 1.7), (13.2, 2.5, 1.95), 0.05)
    m.box((12.35, -5.85, 1.35), (13.35, 5.85, 2.55), 0.1)
    for y in (-4.1, -0.25, 3.6):
        m.lathe((12.95, y, 1.2), (12.95, y, 6.3), [(0, 0.0), (0.0, 0.42), (5.1, 0.42), (5.1, 0.0)], 8,
                cap0=False, cap1=False)
    m.box((11.75, -6.0, 5.1), (12.5, 5.8, 6.1), 0.1)
    # vision slit hoods on the casemate front, hull side stowage
    m.box((3.9, -1.5, 8.2), (4.6, 1.5, 8.75), 0.08, uv=("at", (4.3, 0, 8.6), (0.8, 0, 0.6)))
    m.box((-3.0, -6.05, 6.0), (1.5, -5.6, 7.0), 0.08, uv=PLATE)
    m.lathe((-2.5, 5.95, 6.5), (1.5, 5.95, 6.5), [(0, 0.0), (0.0, 0.42), (4.0, 0.42), (4.0, 0.0)], 8, uv=PLATE,
            cap0=False, cap1=False)

    # ---- running gear ----------------------------------------------------------------------------------------------
    path = [(-9.15, 0.1), (6.95, 0.1), (10.5, 1.35), (11.7, 2.95), (11.6, 4.95), (10.0, 6.3), (-13.2, 5.1),
            (-14.55, 3.85), (-13.4, 2.1)]
    for sy in (-1, 1):
        yo, yi = sy * 8.1, sy * 5.9
        side_n = (0, sy, 0)
        side_at = (0.0, yo, 3.0)
        proj = ("at", side_at, side_n)
        lo, hi = sorted((yi - sy * 0.25, yo + sy * 0.3))
        # front fender
        m.prism([(0.85, 6.85), (9.15, 6.4), (10.6, 5.2), (10.45, 4.95), (9.05, 6.1), (0.85, 6.55)], "y", lo, hi, 0.07)
        # hanging side plates
        for u0, u1 in ((0.357, 0.523), (0.54, 0.634), (0.647, 0.745)):
            a = m.unproject(side_at, side_n, (u0, 0.035))
            b = m.unproject(side_at, side_n, (u1, 0.2))
            x0, x1 = sorted((a[0], b[0]))
            m.box((x0, min(yo, yo - sy * 0.3), a[2]), (x1, max(yo, yo - sy * 0.3), b[2]), 0.07)
        m.box((-12.5, min(yi, yi - sy * 0.25), 1.2), (9.5, max(yi, yi - sy * 0.25), 5.0), 0.0, uv=proj)
        # drive sprocket (front), idler (rear), road wheels
        c = m.unproject(side_at, side_n, (0.2, 0.125))
        wheel(m, (c[0], sy * 7.75, c[2]), sy, 2.35, 1.7, proj, 16)
        c = m.unproject(side_at, side_n, (0.92, 0.118))
        wheel(m, (c[0], sy * 7.75, c[2]), sy, 1.6, 1.7, proj, 14)
        for u in (0.325, 0.47, 0.615, 0.76):
            c = m.unproject(side_at, side_n, (u, 0.058))
            wheel(m, (c[0], sy * 7.75, c[2]), sy, 1.4, 1.7, proj, 12)
    m.sub("TREADSR01").belt(path, -8.1, -5.8, pitch=1.5, lug=0.12, gap=0.2, u_per_unit=0.3333, u_offset=0.13)
    m.sub("TREADSL01").belt(path, 5.9, 8.2, pitch=1.5, lug=0.12, gap=0.2, u_per_unit=0.3333, u_offset=0.13)

    # ---- team colour on the hull ---------------------------------------------------------------------------------
    m.sub("HOUSECOLOR01")
    m.box((12.45, -5.8, 2.35), (13.0, 5.8, 3.45), 0.08)                     # stripe on the front frame
    m.box((-13.1, -4.4, 3.15), (-11.95, -0.8, 5.05), 0.1)                  # rear plate
    for sy in (-1, 1):
        lo, hi = sorted((sy * 6.15, sy * 8.05))
        m.solid([(5.7, lo, 6.6), (5.7, hi, 6.6), (8.7, lo, 6.42), (8.7, hi, 6.42), (5.7, lo, 6.95), (5.7, hi, 6.95),
                 (8.7, lo, 6.77), (8.7, hi, 6.77)], 0.0, uv=("at", (7.2, sy * 7.1, 6.8), (0, 0, 1)))
    # hazard-striped ridge panel on the engine box
    m.prism([(-2.45, 8.25), (-0.05, 8.25), (-1.25, 9.42)], "x", -9.5, -3.7, 0.0)

    # ---- turrets: standard and upgraded (scaled) ---------------------------------------------------------------------
    turret(m, "TURRET01", "TURRETEL", "BARREL01", 1.0)
    turret(m, "TURRETUP01", "TURRETEL01", "BARREL02", 1.2)
    # rear bustle of the upgraded turret, its team colour stripe and barrel sleeve
    m.sub("TURRETUP01")
    m.box((-5.7, -1.3, 10.0), (-3.6, 2.3, 12.9), 0.12)
    m.sub("HOUSECOLOR05").box((-4.1, -0.9, 13.5), (3.3, 1.3, 13.72), 0.05)
    m.sub("HOUSECOLOR04")
    m.lathe((9.7, 0.1, 11.95), (14.5, 0.1, 11.95), [(0, 0.85), (0.15, 1.05), (4.45, 1.05), (4.8, 0.95), (4.8, 0.55),
                                                   (4.0, 0.55)], 12, cap0=False, cap1=False)
    # placeholder mesh at the turret pivot (inside the turret, as in the original)
    m.sub("TURRET").box((-0.9, -0.4, 10.0), (0.1, 0.6, 11.0), 0.0, uv=None)

    # ---- rocket racks (bone space) -----------------------------------------------------------------------------------
    for n, inboard in (("01", 1.0), ("02", -1.0)):
        m.sub("MISSLERACK" + n).local("MISSLERACK" + n)
        m.box((-2.0, -0.47 - 0.32, 0.45), (3.0, -0.47 + 0.32, 0.9), 0.07, uv=PLATE)
        ya, yb = sorted((-0.47, -0.47 + inboard * 1.45))
        m.box((-0.6, ya, -0.7), (0.9, yb, 0.5), 0.08, uv=PLATE)
        m.sub("WEAPONA" + n).local("WEAPONA" + n)
        m.lathe((-3.95, 0, 0), (3.9, 0, 0), [(0.0, 0.3), (0.25, 0.58), (5.9, 0.58), (7.0, 0.36), (7.85, 0.0)], 10,
                cap1=False)
        hc = {"01": "HOUSECOLOR02", "02": "HOUSECOLOR03"}[n]
        m.sub(hc).local(hc)
        for k in range(4):
            a = (0.0, 1.0, 0.0) if k % 2 == 0 else (0.0, 0.0, 1.0)
            sgn = 1.0 if k < 2 else -1.0
            pts = []
            for x, r in ((-4.2, 0.82), (-2.4, 0.82), (-1.5, 0.5), (-4.2, 0.5)):
                for t in (-0.06, 0.06):
                    if k % 2 == 0:
                        pts.append((x, sgn * r, t))
                    else:
                        pts.append((x, t, sgn * r))
            m.solid(pts, 0.0)
        m.lathe((1.5, 0, 0), (2.4, 0, 0), [(0, 0.6), (0.1, 0.66), (0.8, 0.66), (0.9, 0.6)], 10, cap0=False, cap1=False)
        m.local(None)
    m.quads_from_reference("MUZZLEFX01")
    m.quads_from_reference("MUZZLEFX02")


def turret(m, name, el_name, barrel_name, s):
    """Truncated-pyramid turret, scaled about the turret pivot for the upgraded version."""
    px, py, pz = -0.42, 0.09, 9.82

    def P(x, y, z):
        return (px + (x - px) * s, py + (y - py) * s, pz + (z - pz) * s)

    m.sub(name)
    base = [(-3.5, -3.45), (-3.5, 3.65), (1.2, 3.65), (3.2, 1.85), (3.2, -1.65), (1.2, -3.45)]
    top = [(-2.35, -2.35), (-2.35, 2.55), (1.7, 2.55), (2.9, 1.7), (2.9, -1.5), (1.7, -2.35)]
    m.solid([P(x, y, 9.82) for x, y in base] + [P(x, y, 13.0) for x, y in top], 0.07 * s,
            splits=(("y", 0.0), ("x", P(0.95, 0, 0)[0])))
    # elevation block (mantlet)
    lo, hi = m.bbox(el_name)
    m.sub(el_name).box(lo, hi, 0.1 * s)
    # barrel
    lo, hi = m.bbox(barrel_name)
    y, z = (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2
    r = (hi[2] - lo[2]) / 2 * 0.95
    L = hi[0] - lo[0]
    m.sub(barrel_name)
    m.lathe((lo[0], y, z), (hi[0], y, z), [(0.0, r), (L * 0.52, r), (L * 0.53, r * 1.12), (L * 0.58, r * 1.12),
            (L * 0.59, r), (L * 0.84, r), (L * 0.85, r * 1.12), (L, r * 1.12), (L, r * 0.6), (L * 0.92, r * 0.6)], 12,
            cap0=False, cap1=False)

def wheel(m, c, sy, r, width, proj, segs):
    p1 = (c[0], c[1] - sy * width, c[2])
    prof = [(0.0, 0.0), (-0.08, r * 0.2), (0.0, r * 0.28), (0.14, r * 0.34), (0.14, r * 0.7), (0.0, r * 0.78),
            (0.0, r * 0.93), (0.08, r), (width, r)]
    m.lathe(c, p1, prof, segs, uv=proj, cap0=False, cap1=False)
