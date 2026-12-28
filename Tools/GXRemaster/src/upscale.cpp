// GeneralsX @feature dhaap 27/12/2026 gxremaster: upscale helpers (see upscale.h).
#include "upscale.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "filters.h"

namespace gx {

void bleedRgb(Image& img, int iters) {
    if (!img.hasAlpha) return;
    const int w = img.w, h = img.h;
    const size_t n = static_cast<size_t>(w) * h;
    std::vector<uint8_t> known(n);
    size_t knownCount = 0;
    for (size_t i = 0; i < n; ++i) {
        known[i] = img.px[i * 4 + 3] >= 8;
        knownCount += known[i];
    }
    if (knownCount == n || knownCount == 0) return;
    std::vector<float> rgb(n * 3);
    for (size_t i = 0; i < n; ++i)
        for (int c = 0; c < 3; ++c) rgb[i * 3 + c] = img.px[i * 4 + c];
    std::vector<size_t> fresh;
    std::vector<float> freshRgb;
    for (int it = 0; it < iters && knownCount < n; ++it) {
        fresh.clear();
        freshRgb.clear();
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const size_t i = static_cast<size_t>(y) * w + x;
                if (known[i]) continue;
                float acc[3] = {0, 0, 0};
                int cnt = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (!dy && !dx) continue;
                        // same neighbour order as the numpy rolls, so the float sums round identically
                        const size_t j = static_cast<size_t>((y - dy + h) % h) * w + static_cast<size_t>((x - dx + w) % w);
                        if (!known[j]) continue;
                        ++cnt;
                        for (int c = 0; c < 3; ++c) acc[c] += rgb[j * 3 + c];
                    }
                if (cnt) {
                    fresh.push_back(i);
                    for (int c = 0; c < 3; ++c) freshRgb.push_back(acc[c] / static_cast<float>(cnt));
                }
            }
        for (size_t k = 0; k < fresh.size(); ++k) {
            known[fresh[k]] = 1;
            for (int c = 0; c < 3; ++c) rgb[fresh[k] * 3 + c] = freshRgb[k * 3 + c];
        }
        knownCount += fresh.size();
    }
    if (knownCount < n) {
        float mean[3] = {0, 0, 0};  // float32 running sum, like numpy's mean(axis=0)
        for (size_t i = 0; i < n; ++i)
            if (known[i])
                for (int c = 0; c < 3; ++c) mean[c] += rgb[i * 3 + c];
        for (size_t i = 0; i < n; ++i)
            if (!known[i])
                for (int c = 0; c < 3; ++c) rgb[i * 3 + c] = mean[c] / static_cast<float>(knownCount);
    }
    for (size_t i = 0; i < n; ++i)
        for (int c = 0; c < 3; ++c) img.px[i * 4 + c] = static_cast<uint8_t>(std::min(255.0f, std::max(0.0f, rgb[i * 3 + c] + 0.5f)));
}

Image wrapPad(const Image& img, int pad) {
    Image o;
    o.w = img.w + 2 * pad;
    o.h = img.h + 2 * pad;
    o.hasAlpha = img.hasAlpha;
    o.px.resize(static_cast<size_t>(o.w) * o.h * 4);
    for (int y = 0; y < o.h; ++y) {
        const int sy = ((y - pad) % img.h + img.h) % img.h;
        for (int x = 0; x < o.w; ++x) {
            const int sx = ((x - pad) % img.w + img.w) % img.w;
            for (int c = 0; c < 4; ++c)
                o.px[(static_cast<size_t>(y) * o.w + x) * 4 + c] = img.px[(static_cast<size_t>(sy) * img.w + sx) * 4 + c];
        }
    }
    return o;
}

Image builtinUpscale4x(const Image& src) {
    Image up = pilResize(src, src.w * 4, src.h * 4, Filter::Lanczos);
    const Image blur = pilGaussianBlur(up, 2.0f);
    for (size_t i = 0; i < up.px.size(); ++i) {
        if ((i & 3) == 3) continue;
        const float v = up.px[i] + 0.6f * (static_cast<float>(up.px[i]) - static_cast<float>(blur.px[i]));
        up.px[i] = static_cast<uint8_t>(std::min(255.0f, std::max(0.0f, v + 0.5f)));
    }
    return up;
}

static const int kBackprojectIters = 3;

// Real-ESRGAN x4plus "denoises": it lowers contrast and can shift hue, so textures look flat in
// game. Keep the original's low frequencies and add the upscaler's high frequencies:
//     out = gauss(lanczos(orig), s) + (esr - gauss(esr, s)),  s = scale
// then back-project so that box_down(out) == orig: the mip levels the game samples at normal RTS
// zoom keep the original's per-texel contrast.
static Image blendDetail(const Image& orig, const Image& esr) {
    const int W = esr.w, H = esr.h;
    const float scale = static_cast<float>(W) / static_cast<float>(orig.w);
    const size_t n = static_cast<size_t>(W) * H;
    std::vector<float> out(n * 3);
    {
        const Image base = pilGaussianBlur(pilResize(orig, W, H, Filter::Lanczos), scale);
        const Image low = pilGaussianBlur(esr, scale);
        for (size_t i = 0; i < n; ++i)
            for (int c = 0; c < 3; ++c)
                out[i * 3 + c] = static_cast<float>(base.px[i * 4 + c]) + (static_cast<float>(esr.px[i * 4 + c]) - static_cast<float>(low.px[i * 4 + c]));
    }
    Image cur;
    cur.alloc(W, H);
    auto quantise = [&]() {
        for (size_t i = 0; i < n; ++i)
            for (int c = 0; c < 3; ++c) cur.px[i * 4 + c] = static_cast<uint8_t>(std::min(255.0f, std::max(0.0f, out[i * 3 + c] + 0.5f)));
    };
    for (int it = 0; it < kBackprojectIters; ++it) {
        quantise();
        const Image down = pilResize(cur, orig.w, orig.h, Filter::Box);
        for (int c = 0; c < 3; ++c) {
            Plane d(orig.w, orig.h);
            for (size_t i = 0; i < d.v.size(); ++i) d.v[i] = static_cast<float>(orig.px[i * 4 + c]) - static_cast<float>(down.px[i * 4 + c]);
            const Plane up = pilResizeF(d, W, H, Filter::Bicubic);
            for (size_t i = 0; i < n; ++i) out[i * 3 + c] += up.v[i];
        }
    }
    quantise();
    return cur;
}

Image cropImage(const Image& img, int x0, int y0, int w, int h) {
    Image o;
    o.w = w;
    o.h = h;
    o.hasAlpha = img.hasAlpha;
    o.px.resize(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y)
        std::copy_n(&img.px[(static_cast<size_t>(y + y0) * img.w + x0) * 4], static_cast<size_t>(w) * 4, &o.px[static_cast<size_t>(y) * w * 4]);
    return o;
}

Image finishUpscale(const Image& src, const Image& up4, bool wrapped, const std::string& alphaKind, int ow, int oh) {
    Image rgb = blendDetail(src, up4);
    Image alphaSrc = src;
    if (wrapped) {
        const int k = rgb.w / src.w;
        rgb = cropImage(rgb, kWrapPad * k, kWrapPad * k, rgb.w - 2 * kWrapPad * k, rgb.h - 2 * kWrapPad * k);
        alphaSrc = cropImage(src, kWrapPad, kWrapPad, src.w - 2 * kWrapPad, src.h - 2 * kWrapPad);
    }
    if (rgb.w != ow || rgb.h != oh) rgb = pilResize(rgb, ow, oh, Filter::Lanczos);
    const bool useAlpha = src.hasAlpha && (alphaKind == "binary" || alphaKind == "smooth");
    rgb.hasAlpha = useAlpha;
    if (useAlpha) {
        const Image a = pilResize(alphaSrc, ow, oh, Filter::Lanczos);
        const bool binary = alphaKind == "binary";
        for (size_t i = 3; i < rgb.px.size(); i += 4) rgb.px[i] = binary ? (a.px[i] >= 128 ? 255 : 0) : a.px[i];
    } else {
        for (size_t i = 3; i < rgb.px.size(); i += 4) rgb.px[i] = 255;
    }
    return rgb;
}

bool qualityGate(const Image& source, const Image& result, const std::string& alphaKind, const GateLimits& lim, std::string& why) {
    if (result.w < source.w || result.h < source.h || result.px.size() != static_cast<size_t>(result.w) * result.h * 4) {
        why = "wrong size";
        return false;
    }
    const Image down = pilResize(result, source.w, source.h, Filter::Box);
    const size_t n = static_cast<size_t>(source.w) * source.h;
    const bool binary = alphaKind == "binary", smooth = alphaKind == "smooth";
    // Integer sums only: the verdict is the same on every machine.
    int64_t absLuma = 0, shift[3] = {0, 0, 0}, count = 0, alphaFlips = 0, alphaShift = 0;
    int64_t sumS = 0, sumD = 0, sqS = 0, sqD = 0;  // luma in 1/1000 steps: 255000^2 * 2^24 texels fits
    for (size_t i = 0; i < n; ++i) {
        const uint8_t* s = &source.px[i * 4];
        const uint8_t* d = &down.px[i * 4];
        if (binary) alphaFlips += (s[3] >= 128) != (d[3] >= 128);
        if (smooth) alphaShift += static_cast<int>(d[3]) - static_cast<int>(s[3]);
        // Colour is judged where the texture is clearly visible; edge texels of cut-outs legitimately
        // move when they are resampled.
        if (source.hasAlpha && (binary || smooth) && s[3] < 128) continue;
        ++count;
        const int ls = 299 * s[0] + 587 * s[1] + 114 * s[2], ld = 299 * d[0] + 587 * d[1] + 114 * d[2];
        absLuma += std::abs(ls - ld);
        sumS += ls / 100;
        sumD += ld / 100;
        sqS += static_cast<int64_t>(ls / 100) * (ls / 100);
        sqD += static_cast<int64_t>(ld / 100) * (ld / 100);
        for (int c = 0; c < 3; ++c) shift[c] += static_cast<int>(d[c]) - static_cast<int>(s[c]);
    }
    const double cnt = count > 0 ? static_cast<double>(count) : 1.0;
    const double meanAbs = static_cast<double>(absLuma) / 1000.0 / cnt;
    double maxShift = 0.0;
    for (int c = 0; c < 3; ++c) maxShift = std::max(maxShift, std::fabs(static_cast<double>(shift[c]) / cnt));
    const double flips = static_cast<double>(alphaFlips) / static_cast<double>(n);
    const double aShift = std::fabs(static_cast<double>(alphaShift) / static_cast<double>(n));
    if (std::getenv("GXREMASTER_GATE_LOG"))
        std::fprintf(stderr, "GATE %s %s luma=%.3f shift=%.3f flips=%.5f ashift=%.3f\n", lim.name, alphaKind.c_str(), meanAbs, maxShift,
                     flips, aShift);
    // variance * count^2, in (luma * 10)^2 units
    const double varS = static_cast<double>(sqS) * cnt - static_cast<double>(sumS) * static_cast<double>(sumS);
    const double varD = static_cast<double>(sqD) * cnt - static_cast<double>(sumD) * static_cast<double>(sumD);
    const double keep = lim.minContrastPercent / 100.0;
    const bool flat = varS > 16.0 * 100.0 * cnt * cnt && varD < keep * keep * varS;  // source deviation above 4 levels
    if (flat) why = "contrast lost";
    else if (meanAbs > lim.maxLumaDiff) why = "luma differs by " + std::to_string(meanAbs);
    else if (maxShift > lim.maxColourShift) why = "colour shift " + std::to_string(maxShift);
    else if (binary && flips > lim.maxAlphaFlips) why = "cut-out alpha changed";
    else if (smooth && aShift > lim.maxAlphaShift) why = "alpha coverage changed";
    else return true;
    return false;
}

}  // namespace gx
