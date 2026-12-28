// GeneralsX @feature dhaap 27/12/2026 gxremaster: normal and roughness/metal/AO sidecars.
// Port of hdassets.py height_from_albedo_v2 / normal_from_height / rma_from_albedo. The tuning
// constants are the Python ones: change them there first, then here.
#include "maps.h"

#include <algorithm>
#include <cmath>

#include "filters.h"

namespace gx {

namespace {

struct Albedo {
    int w = 0, h = 0;
    Plane r, g, b, a;  // 0..1
};

double meanLuma(const Image& img) {
    double s = 0.0;
    const size_t n = static_cast<size_t>(img.w) * img.h;
    for (size_t i = 0; i < n; ++i) {
        const float r = img.px[i * 4] / 255.0f, g = img.px[i * 4 + 1] / 255.0f, b = img.px[i * 4 + 2] / 255.0f;
        s += r * 0.299f + g * 0.587f + b * 0.114f;
    }
    return n ? s / static_cast<double>(n) : 0.0;
}

// _load_rgba + the night/day swap + the Lanczos reduction to maxDim.
Albedo loadAlbedo(const Image& albedo, const Image* day, int maxDim) {
    Image src = albedo;
    if (!src.hasAlpha)
        for (size_t i = 3; i < src.px.size(); i += 4) src.px[i] = 255;
    if (day && day->w == albedo.w && day->h == albedo.h && meanLuma(albedo) < 0.85 * meanLuma(*day)) {
        // really darker: night variant, use the day colours (alpha stays the night texture's)
        for (size_t i = 0; i < src.px.size(); i += 4) {
            src.px[i] = day->px[i];
            src.px[i + 1] = day->px[i + 1];
            src.px[i + 2] = day->px[i + 2];
        }
    }
    if (std::max(src.w, src.h) > maxDim) {
        const double f = static_cast<double>(maxDim) / std::max(src.w, src.h);
        src = pilResize(src, std::max(4, static_cast<int>(src.w * f)), std::max(4, static_cast<int>(src.h * f)), Filter::Lanczos);
    }
    Albedo o;
    o.w = src.w;
    o.h = src.h;
    o.r = Plane(src.w, src.h);
    o.g = Plane(src.w, src.h);
    o.b = Plane(src.w, src.h);
    o.a = Plane(src.w, src.h);
    for (size_t i = 0, n = o.r.v.size(); i < n; ++i) {
        o.r.v[i] = src.px[i * 4] / 255.0f;
        o.g.v[i] = src.px[i * 4 + 1] / 255.0f;
        o.b.v[i] = src.px[i * 4 + 2] / 255.0f;
        o.a.v[i] = src.px[i * 4 + 3] / 255.0f;
    }
    return o;
}

Plane coverage(const Plane& alpha) {
    Plane cov(alpha.w, alpha.h);
    double sum = 0.0;
    for (size_t i = 0; i < cov.v.size(); ++i) {
        cov.v[i] = smoothstep(0.25f, 0.6f, alpha.v[i]);
        sum += cov.v[i];
    }
    // alpha (nearly) all zero: the material does not use it (opaque DXT5 with an empty alpha channel)
    if (sum / static_cast<double>(cov.v.size()) < 0.1) std::fill(cov.v.begin(), cov.v.end(), 1.0f);
    return cov;
}

// Replace texels with low coverage m by a normalised-convolution average of the covered ones.
Plane fillHoles(const Plane& v, const Plane& m) {
    const size_t n = v.v.size();
    Plane vm(v.w, v.h), est(v.w, v.h, 0.0f);
    std::vector<uint8_t> have(n, 0);
    for (size_t i = 0; i < n; ++i) vm.v[i] = v.v[i] * m.v[i];
    size_t missing = n;
    for (double sig : {2.0, 6.0, 18.0, 54.0}) {
        if (!missing) break;
        const Plane num = ndGauss(vm, sig), den = ndGauss(m, sig);
        for (size_t i = 0; i < n; ++i)
            if (!have[i] && den.v[i] > 0.02f) {
                est.v[i] = num.v[i] / den.v[i];
                have[i] = 1;
                --missing;
            }
    }
    if (missing) {
        double sv = 0.0, sm = 0.0;
        for (size_t i = 0; i < n; ++i) {
            sv += vm.v[i];
            sm += m.v[i];
        }
        const float fill = static_cast<float>(sv / std::max(sm, 1e-4));
        for (size_t i = 0; i < n; ++i)
            if (!have[i]) est.v[i] = fill;
    }
    Plane out(v.w, v.h);
    for (size_t i = 0; i < n; ++i) out.v[i] = m.v[i] * v.v[i] + (1.0f - m.v[i]) * est.v[i];
    return out;
}

// b / max(percentile(|b[mask]|, pct), floor)
void normBand(Plane& b, const std::vector<uint8_t>& inside, bool anyInside, double pct, double floorV) {
    std::vector<float> sel;
    sel.reserve(b.v.size());
    for (size_t i = 0; i < b.v.size(); ++i)
        if (!anyInside || inside[i]) sel.push_back(std::fabs(b.v[i]));
    const float scale = static_cast<float>(std::max(percentile(sel, pct), floorV));
    for (float& x : b.v) x /= scale;
}

Plane sub(const Plane& a, const Plane& b) {
    Plane o(a.w, a.h);
    for (size_t i = 0; i < o.v.size(); ++i) o.v[i] = a.v[i] - b.v[i];
    return o;
}

inline float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
inline float softLimit(float x) { return static_cast<float>(detTanh(x / 2.0f)) * 2.0f; }

struct Masks {
    std::vector<uint8_t> inside;
    bool any = false, all = true;
};

Masks insideMask(const Plane& cov) {
    Masks m;
    m.inside.resize(cov.v.size());
    for (size_t i = 0; i < cov.v.size(); ++i) {
        m.inside[i] = cov.v[i] > 0.5f;
        m.any = m.any || m.inside[i];
        m.all = m.all && m.inside[i];
    }
    return m;
}

Plane luma(const Plane& r, const Plane& g, const Plane& b) {
    Plane L(r.w, r.h);
    for (size_t i = 0; i < L.v.size(); ++i) L.v[i] = r.v[i] * 0.299f + g.v[i] * 0.587f + b.v[i] * 0.114f;
    return L;
}

}  // namespace

Image makeNormalMap(const Image& albedo, const Image* day) {
    const Albedo A = loadAlbedo(albedo, day, kNormalMaxDim);
    const int W = A.w, H = A.h;
    const size_t n = static_cast<size_t>(W) * H;
    const double ss = std::sqrt(std::max(H, W) / 256.0);  // feature scale grows with resolution (sqrt)
    const Plane cov = coverage(A.a);
    const Masks mk = insideMask(cov);
    Plane L = luma(A.r, A.g, A.b);
    if (!mk.all) L = fillHoles(L, cov);
    auto G = [&](const Plane& x, double s) { return ndGauss(x, s * ss); };
    const Plane L0 = G(L, 0.5);

    // band-pass detail, each normalised per texture (floors keep genuinely flat textures flat)
    Plane fine = sub(L0, G(L, 2.0));
    normBand(fine, mk.inside, mk.any, 95, 0.02);
    Plane med = sub(G(L, 1.5), G(L, 6.0));
    normBand(med, mk.inside, mk.any, 95, 0.025);
    Plane broad = sub(G(L, 4.0), G(L, 16.0));
    normBand(broad, mk.inside, mk.any, 95, 0.03);
    {
        // flat colour suppression: local contrast of the luminance
        const Plane mean3 = G(L, 3.0);
        Plane L2(W, H);
        for (size_t i = 0; i < n; ++i) L2.v[i] = L.v[i] * L.v[i];
        const Plane m2 = G(L2, 3.0);
        for (size_t i = 0; i < n; ++i) {
            const float sd = std::sqrt(std::max(m2.v[i] - mean3.v[i] * mean3.v[i], 0.0f));
            const float wflat = smoothstep(0.006f, 0.03f, sd);
            fine.v[i] *= wflat;
            med.v[i] *= 0.4f + 0.6f * wflat;
        }
    }

    // panel lines (thin dark lines = grooves) and painted highlights (thin bright lines = ridges)
    const int size = ss <= 1.0 ? 3 : 5;
    Plane darkN = sub(ndGreyClosing(L0, size), L0);
    Plane brightN = sub(L0, ndGreyOpening(L0, size));
    normBand(darkN, mk.inside, mk.any, 98, 0.05);
    normBand(brightN, mk.inside, mk.any, 98, 0.05);
    Plane lines(W, H);
    for (size_t i = 0; i < n; ++i) {
        darkN.v[i] = clampf(darkN.v[i], 0.0f, 1.5f);
        brightN.v[i] = clampf(brightN.v[i], 0.0f, 1.5f);
        lines.v[i] = -darkN.v[i] + 0.5f * brightN.v[i];
    }
    lines = ndGauss(lines, 0.6);

    // rounded plates between seams / strong edges
    Plane bevel(W, H, 0.0f);
    {
        const Plane L1 = G(L, 1.0);
        const Plane sx = ndSobel(L1, 1), sy = ndSobel(L1, 0);
        Plane gm(W, H);
        std::vector<float> sel;
        for (size_t i = 0; i < n; ++i) {
            gm.v[i] = detHypot(sx.v[i], sy.v[i]) / 8.0f;
            if (mk.inside[i]) sel.push_back(gm.v[i]);
        }
        const float gscale = static_cast<float>(std::max(mk.any ? percentile(sel, 97) : 0.0, 0.02));
        std::vector<uint8_t> notEdge(n);
        size_t edgeInside = 0, insideCount = 0, notEdges = 0;
        for (size_t i = 0; i < n; ++i) {
            const bool edge = darkN.v[i] > 0.45f || gm.v[i] / gscale > 0.6f || cov.v[i] < 0.5f;
            notEdge[i] = !edge;
            notEdges += !edge;
            if (mk.inside[i]) {
                ++insideCount;
                edgeInside += edge;
            }
        }
        const double density = insideCount ? static_cast<double>(edgeInside) / static_cast<double>(insideCount) : 1.0;
        const float wbev = clampf(static_cast<float>(1.0 - (density - 0.10) / 0.18), 0.0f, 1.0f);
        if (wbev > 0.0f && notEdges) {
            const int pad = static_cast<int>(24 * ss);
            const Plane d = edtWrapped(notEdge, W, H, pad);
            const float r = static_cast<float>(3.0 * ss);
            for (size_t i = 0; i < n; ++i) bevel.v[i] = 1.0f - static_cast<float>(detExp(-d.v[i] / r));
            bevel = G(bevel, 0.7);
            double mean = 0.0;
            for (size_t i = 0; i < n; ++i)
                if (mk.inside[i]) mean += bevel.v[i];
            mean = insideCount ? mean / static_cast<double>(insideCount) : 0.0;
            for (size_t i = 0; i < n; ++i) bevel.v[i] = (bevel.v[i] - static_cast<float>(mean)) * wbev;
        }
    }

    Plane h(W, H);
    for (size_t i = 0; i < n; ++i)
        h.v[i] = 0.30f * softLimit(fine.v[i]) + 0.55f * softLimit(med.v[i]) + 0.45f * softLimit(broad.v[i]) + 0.55f * lines.v[i] +
                 0.9f * bevel.v[i];
    if (!mk.all) h = fillHoles(h, cov);

    // normal_from_height: per-texture strength normalisation (90th percentile tilt -> target), soft limit
    const float target = 0.5f, gmax = 1.4f;
    const Plane gx = ndSobel(h, 1), gy = ndSobel(h, 0);
    std::vector<float> sel;
    for (size_t i = 0; i < n; ++i)
        if (mk.inside[i]) sel.push_back(detHypot(gx.v[i] / 8.0f, gy.v[i] / 8.0f));
    const float p = mk.any ? static_cast<float>(percentile(sel, 90)) : 0.0f;
    const float s = target / std::max(p, 0.04f);  // floor: nearly featureless textures stay subtle

    Image out;
    out.alloc(W, H);
    for (size_t i = 0; i < n; ++i) {
        const float dx = gx.v[i] / 8.0f, dy = gy.v[i] / 8.0f;
        const float gs = detHypot(dx, dy) * s;
        const float lim = gmax * static_cast<float>(detTanh(gs / gmax)) / std::max(gs, 1e-6f);
        const float k = smoothstep(0.2f, 0.8f, cov.v[i]);  // flat in holes, eased in over the alpha edge
        const float nx = -dx * s * lim * k, ny = -dy * s * lim * k;
        const float inv = 1.0f / std::sqrt(nx * nx + ny * ny + 1.0f);
        const float c[3] = {nx * inv, ny * inv, inv};
        for (int j = 0; j < 3; ++j)
            out.px[i * 4 + j] = static_cast<uint8_t>(clampf(std::nearbyint((c[j] * 0.5f + 0.5f) * 255.0f), 0.0f, 255.0f));
    }
    return out;
}

Image makeRmaMap(const Image& albedo, const Image* day, const std::string& cls) {
    Albedo A = loadAlbedo(albedo, day, kRmaMaxDim);
    const int W = A.w, H = A.h;
    const size_t n = static_cast<size_t>(W) * H;
    const double ss = std::sqrt(std::max(H, W) / 256.0);
    const Plane cov = coverage(A.a);
    const Masks mk = insideMask(cov);
    if (!mk.all) {
        A.r = fillHoles(A.r, cov);
        A.g = fillHoles(A.g, cov);
        A.b = fillHoles(A.b, cov);
    }
    auto G = [&](const Plane& x, double s) { return ndGauss(x, s * ss); };
    const Plane L = luma(A.r, A.g, A.b);
    Plane sat(W, H), L2(W, H), bmr(W, H);
    for (size_t i = 0; i < n; ++i) {
        const float mx = std::max(A.r.v[i], std::max(A.g.v[i], A.b.v[i]));
        const float mn = std::min(A.r.v[i], std::min(A.g.v[i], A.b.v[i]));
        sat.v[i] = (mx - mn) / std::max(mx, 1e-3f);
        L2.v[i] = L.v[i] * L.v[i];
        bmr.v[i] = A.b.v[i] - A.r.v[i];
    }
    // grain / noise: local standard deviation of the luminance (absolute, so flat textures stay smooth)
    Plane noise(W, H);
    {
        const Plane m1 = G(L, 1.5), m2 = G(L2, 1.5);
        for (size_t i = 0; i < n; ++i)
            noise.v[i] = smoothstep(0.012f, 0.07f, std::sqrt(std::max(m2.v[i] - m1.v[i] * m1.v[i], 0.0f)));
    }
    // smoothed colour statistics: class masks must not flip per texel
    const Plane Ls = G(L, 1.0), sats = G(sat, 1.0), cool = G(bmr, 1.5);
    const Plane rs = G(A.r, 1.0), gs = G(A.g, 1.0), bs = G(A.b, 1.0);

    float metalScale = 0.6f, paintRough = 0.56f;
    if (cls == "vehicle") {
        metalScale = 0.9f;
        paintRough = 0.50f;
    } else if (cls == "infantry") {
        metalScale = 0.35f;
        paintRough = 0.62f;
    } else if (cls == "static") {
        metalScale = 0.4f;
        paintRough = 0.62f;
    }
    const bool isStatic = cls == "static";
    const bool isVehicle = cls == "vehicle";

    Plane earthy(W, H), metal(W, H);
    for (size_t i = 0; i < n; ++i) {
        earthy.v[i] = clampf((rs.v[i] - gs.v[i] + 0.03f) * 10.0f, 0.0f, 1.0f) *
                      clampf(((gs.v[i] - bs.v[i]) - 0.2f * (rs.v[i] - bs.v[i])) * 8.0f, 0.0f, 1.0f) *
                      (1.0f - smoothstep(0.55f, 0.8f, sats.v[i]));
        // bare metal: smooth, desaturated mid greys; cool greys more, warm (concrete, sand dust) less
        metal.v[i] = (1.0f - smoothstep(0.10f, 0.28f, sats.v[i])) * smoothstep(0.14f, 0.32f, Ls.v[i]) *
                     (1.0f - smoothstep(0.86f, 0.98f, Ls.v[i])) * (1.0f - 0.65f * noise.v[i]) *
                     clampf(0.75f + cool.v[i] * 6.0f, 0.35f, 1.25f) * (1.0f - earthy.v[i]);
    }
    metal = G(metal, 1.0);
    for (float& x : metal.v) x = clampf(x * metalScale, 0.0f, 1.0f);

    // cavity: thin dark grooves + medium-scale darker-than-surroundings
    const Plane L0 = G(L, 0.5);
    const int size = ss <= 1.0 ? 3 : 5;
    Plane grooveN = sub(ndGreyClosing(L0, size), L0);
    normBand(grooveN, mk.inside, mk.any, 98, 0.06);
    Plane hollowN = sub(G(L, 5.0), G(L, 1.2));
    for (float& x : hollowN.v) x = std::max(x, 0.0f);
    normBand(hollowN, mk.inside, mk.any, 97, 0.05);
    Plane cavity(W, H);
    for (size_t i = 0; i < n; ++i)
        cavity.v[i] = clampf(0.6f * clampf(grooveN.v[i], 0.0f, 1.2f) + 0.5f * clampf(hollowN.v[i], 0.0f, 1.2f), 0.0f, 1.0f);
    const Plane cavS = ndGauss(cavity, 0.6 * ss);

    Plane rough(W, H), rubber(W, H), glass(W, H);
    for (size_t i = 0; i < n; ++i) {
        // vehicles: tan / olive / sand camouflage is paint on steel, not matte earth
        const float earthyPaint = earthy.v[i] * (isVehicle ? 0.3f : 1.0f);
        const float paint = smoothstep(0.14f, 0.4f, sats.v[i]) * (1.0f - earthyPaint) * (1.0f - metal.v[i]);
        rubber.v[i] = (1.0f - smoothstep(0.07f, 0.18f, Ls.v[i])) * (1.0f - smoothstep(0.15f, 0.35f, sats.v[i])) * (isStatic ? 0.0f : 1.0f);
        float gl = (1.0f - smoothstep(0.06f, 0.18f, Ls.v[i])) * (1.0f - noise.v[i]) * clampf(0.5f + cool.v[i] * 10.0f, 0.0f, 1.0f) *
                   (isStatic ? 1.0f : 0.0f);
        // lighter window panes on buildings: clearly blue, smooth, not bright
        gl = std::max(gl, smoothstep(0.05f, 0.14f, cool.v[i]) * (1.0f - noise.v[i]) * (1.0f - smoothstep(0.55f, 0.75f, Ls.v[i])) *
                              (isStatic ? 0.7f : 0.0f));
        glass.v[i] = gl;
        const float rMatte = 0.82f + 0.12f * noise.v[i];
        const float rPaint = paintRough + 0.18f * noise.v[i];
        const float rMetal = 0.30f + 0.28f * noise.v[i];
        float r = metal.v[i] * rMetal + (1.0f - metal.v[i]) * (paint * rPaint + (1.0f - paint) * rMatte);
        r = r + (0.92f - r) * rubber.v[i];
        r = r + (0.14f - r) * gl;
        r = r + 0.10f * cavity.v[i];
        rough.v[i] = r;
    }
    rough = G(rough, 0.7);

    Image out;
    out.alloc(W, H);
    for (size_t i = 0; i < n; ++i) {
        const float r = clampf(rough.v[i], 0.06f, 0.97f);
        const float m = metal.v[i] * (1.0f - rubber.v[i]) * (1.0f - glass.v[i]);
        const float ao = 1.0f - 0.45f * cavS.v[i];
        // holes (alpha-tested away): neutral matte
        const float k = smoothstep(0.2f, 0.8f, cov.v[i]);
        const float c[3] = {r * k + 0.85f * (1.0f - k), m * k, ao * k + 1.0f * (1.0f - k)};
        for (int j = 0; j < 3; ++j) out.px[i * 4 + j] = static_cast<uint8_t>(clampf(std::nearbyint(c[j] * 255.0f), 0.0f, 255.0f));
    }
    return out;
}

}  // namespace gx
