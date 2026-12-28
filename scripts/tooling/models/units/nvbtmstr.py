# GeneralsX @feature dhaap 27/12/2026 Rebuilt model: China Battlemaster tank (NVBtMstr).
"""Parametric description of the Battlemaster. Model space: x forward, z up, units = world units."""
import math

REF = "nvbtmstr.ref.json"
OUTPUTS = (("nvbtmstr.w3d", "NVBTMSTR", {}),
           ("nvbtmstr_d.w3d", "NVBTMSTR_D", {"nvbtmstr.tga": "nvbtmstr_d.tga"}))

DARK = ("rect", 0.03, 0.385, 0.44, 0.40)      # dark band of the hull side
PLATE = ("rect", 0.80, 0.545, 0.835, 0.58)    # plain deck plate
LINK = (0.445, 0.476, 0.306, 0.374)           # one painted track link


def build(m):
    m.sub("CHASSIS")
    W = 5.05
    # ---- hull -------------------------------------------------------------------------------------------------------
    m.prism([(-8.8, 1.7), (11.05, 1.7), (12.4, 4.7), (10.35, 5.85), (9.05, 6.72), (-10.1, 6.72), (-11.35, 4.45)],
            "y", -W, W, 0.12)
    # turret platform across the hull and the fenders
    m.solid([(x, y, 5.8) for x in (-2.85, 6.25) for y in (-7.8, 7.8)] +
            [(x, y, 7.1) for x in (-2.65, 6.05) for y in (-7.65, 7.65)], 0.1)
    # driver's hood on the right of the glacis
    m.prism([(7.6, 5.0), (7.6, 6.2), (10.75, 6.2), (12.0, 5.0)], "y", -3.62, 0.08, 0.1)
    m.lathe((9.2, -1.75, 6.2), (9.2, -1.75, 6.34), [(0, 1.05), (0.1, 1.05), (0.14, 0.95), (0.14, 0.0)], 12,
            uv=("at", (8.9, -1.8, 6.2), (0, 0, 1)), cap0=False, cap1=False)
    # ---- running gear ----------------------------------------------------------------------------------------------
    path = [(-8.85, 0.1), (8.85, 0.1), (12.75, 2.2), (13.35, 3.35), (12.75, 4.75), (11.6, 5.3), (-11.8, 5.3),
            (-12.85, 4.55), (-13.0, 3.45), (-12.66, 2.3)]
    for sy in (-1, 1):
        yo, yi = sy * 8.3, sy * 5.1
        side_n = (0, sy, 0)
        side_at = (0.0, yo, 3.0)
        proj = ("at", side_at, side_n)
        lo, hi = (yi, yo) if sy > 0 else (yo, yi)
        # fender with sloped ends
        m.prism([(-12.0, 5.75), (11.75, 5.75), (12.75, 4.85), (12.55, 4.6), (11.6, 5.38), (-11.85, 5.38),
                 (-12.9, 4.6), (-12.95, 4.9)], "y", lo - 0.05, hi + 0.05, 0.07)
        # side skirt: five hanging plates like the painted ones
        for a, b in ((-11.6, -7.0), (-6.75, -2.2), (-1.95, 2.6), (2.85, 7.4), (7.65, 11.4)):
            m.prism([(a, 5.4), (b, 5.4), (b - 0.12, 1.9), (a + 0.12, 1.9)], "y", min(yo, yo - sy * 0.26),
                    max(yo, yo - sy * 0.26), 0.07)
        m.box((-11.5, min(yi, yi + sy * 0.2), 1.5), (11.8, max(yi, yi + sy * 0.2), 5.3), 0.0, uv=proj)
        for u in (0.215, 0.355, 0.497, 0.645, 0.79):
            c = m.unproject(side_at, side_n, (u, 0.062))
            wheel(m, (c[0], sy * 8.1, c[2]), sy, 1.5, 2.5, proj)
        for x, z, r in ((-11.4, 3.5, 1.2), (11.7, 3.5, 1.2)):
            wheel(m, (x, sy * 8.1, z), sy, r, 2.5, proj)
        m.belt(path, yi + sy * 0.12, yo - sy * 0.12, pitch=1.05, lug=0.1, strip=LINK, edges=False)

    # ---- team colour on the hull: rear box and front fender flaps ------------------------------------------------
    m.sub("HOUSECOLOR01")
    m.box((-12.5, -2.3, 3.6), (-10.3, 2.3, 6.42), 0.12)
    for sy in (-1, 1):
        lo, hi = sorted((sy * 5.85, sy * 7.5))
        m.prism([(9.3, 5.78), (10.7, 6.62), (10.7, 6.76), (9.3, 5.92)], "y", lo, hi, 0.0,
                uv=("at", (10.0, sy * 6.7, 6.3), (-0.51, 0, 0.86)))

    # ---- turret -----------------------------------------------------------------------------------------------------
    m.sub("TURRET01")
    # cast dome: rounded rings, smooth shaded
    def ring(ax, by, z, cx=1.95, p=2.6, n=28):
        pts = []
        for k in range(n):
            t = 2 * math.pi * k / n
            c, sn = math.cos(t), math.sin(t)
            pts.append((cx + ax * math.copysign(abs(c) ** (2 / p), c), by * math.copysign(abs(sn) ** (2 / p), sn), z))
        return pts
    m.loft([ring(6.8, 5.72, 7.3), ring(6.72, 5.62, 8.3), ring(6.35, 5.3, 9.3), ring(5.6, 4.75, 10.15),
            ring(4.6, 4.05, 10.75), ring(3.6, 3.3, 11.0)],
           uv=("planar", (2.0, 0.0, 11.0), (0, 0, 1), (0.35, 0.515, 0.70, 0.91)))
    m.lathe((2.5, 0.0, 6.95), (2.5, 0.0, 7.35), [(0, 4.9), (0.4, 4.9)], 20, uv=DARK, cap0=False, cap1=False)
    # commander's cupola
    c = (2.2, 2.5)
    m.lathe((c[0], c[1], 9.6), (c[0], c[1], 12.2), [(0, 2.2), (2.3, 1.98), (2.48, 1.9), (2.6, 1.72), (2.6, 0.0)], 16,
            cap0=False, cap1=False)
    m.lathe((c[0], c[1], 12.2), (c[0], c[1], 12.34), [(0, 1.3), (0.1, 1.3), (0.14, 1.2), (0.14, 0.0)], 12,
            uv=("at", (2.2, 2.5, 12.2), (0, 0, 1)), cap0=False, cap1=False)
    # mast with the two roofed racks on the right side
    m.box((0.1, -4.2, 9.6), (2.2, -3.0, 14.55), 0.1)
    m.prism([(-4.75, 11.85), (-2.45, 11.85), (-2.45, 12.3), (-3.6, 13.25), (-4.75, 12.3)], "x", -2.2, 5.6, 0.07)
    m.prism([(-4.3, 13.6), (-2.9, 13.6), (-2.9, 13.85), (-3.6, 14.4), (-4.3, 13.85)], "x", -0.75, 3.55, 0.06)
    # team colour boxes on the turret sides
    m.sub("HOUSECOLOR03")
    for sy in (-1, 1):
        pts = [(5.0, 7.9), (6.85, 7.9), (6.55, 9.5), (5.0, 9.5)]
        m.solid([(x, sy * y, z) for x in (-1.4, 1.5) for y, z in pts], 0.1)

    # ---- gun --------------------------------------------------------------------------------------------------------
    m.sub("BARREL01")
    m.solid([(5.9, y, z) for y in (-1.6, 1.6) for z in (7.6, 10.5)] +
            [(9.8, y, z) for y in (-1.1, 1.1) for z in (8.05, 9.95)], 0.14)
    m.lathe((9.7, 0, 9.02), (24.55, 0, 9.02), [(0.0, 0.8), (0.5, 0.8), (0.62, 0.66), (13.6, 0.6), (13.7, 0.72),
            (14.85, 0.72), (14.85, 0.42), (13.9, 0.42)], 14, cap0=False, cap1=False)
    m.sub("HOUSECOLOR02")
    m.lathe((14.1, 0, 9.02), (18.5, 0, 9.02), [(0.0, 0.84), (0.12, 0.98), (4.28, 0.98), (4.4, 0.84)], 14,
            cap0=False, cap1=False)
    m.quads_from_reference("MUZZLEFX01")


def wheel(m, c, sy, r, width, proj):
    p1 = (c[0], c[1] - sy * width, c[2])
    prof = [(0.0, 0.0), (-0.08, r * 0.22), (0.0, r * 0.30), (0.14, r * 0.36), (0.14, r * 0.66), (0.0, r * 0.74),
            (0.0, r * 0.93), (0.08, r), (width, r)]
    m.lathe(c, p1, prof, 12, uv=proj, cap0=False, cap1=False)
