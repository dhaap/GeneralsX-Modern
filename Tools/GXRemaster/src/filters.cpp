// GeneralsX @feature dhaap 27/12/2026 gxremaster: image filters (Pillow and scipy.ndimage ports).
#include "filters.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace gx {

// --------------------------------------------------------------------------- deterministic maths
double detExp(double x) {
    if (x < -700.0) return 0.0;
    if (x > 700.0) x = 700.0;
    const double k = std::floor(x * 1.4426950408889634 + 0.5);
    // ln 2 in two parts, so that x - k * ln2 keeps full precision
    const double r = (x - k * 0.693147180369123816490) - k * 1.90821492927058770002e-10;
    double term = 1.0, sum = 1.0;
    for (int i = 1; i <= 14; ++i) {
        term = term * r / i;
        sum += term;
    }
    return std::ldexp(sum, static_cast<int>(k));
}

double detSin(double x) {
    const double k = std::floor(x * 0.31830988618379067154 + 0.5);
    const double r = (x - k * 3.14159265358979311600) - k * 1.2246467991473531772e-16;
    const double r2 = r * r;
    double term = r, sum = r;
    for (int i = 1; i <= 10; ++i) {
        term = -term * r2 / ((2 * i) * (2 * i + 1));
        sum += term;
    }
    return (static_cast<long long>(k) & 1) ? -sum : sum;
}

double detTanh(double x) {
    if (x > 20.0) return 1.0;
    if (x < -20.0) return -1.0;
    const double t = detExp(2.0 * x);
    return (t - 1.0) / (t + 1.0);
}

// ---------------------------------------------------------------------------------------- Pillow
static double filterValue(Filter f, double x) {
    switch (f) {
        case Filter::Box:
            return (x > -0.5 && x <= 0.5) ? 1.0 : 0.0;
        case Filter::Bicubic: {
            const double a = -0.5;
            if (x < 0.0) x = -x;
            if (x < 1.0) return ((a + 2.0) * x - (a + 3.0)) * x * x + 1;
            if (x < 2.0) return (((x - 5) * x + 8) * x - 4) * a;
            return 0.0;
        }
        case Filter::Lanczos: {
            if (x < -3.0 || x >= 3.0) return 0.0;
            auto sinc = [](double v) {
                if (v == 0.0) return 1.0;
                v *= 3.14159265358979323846;
                return detSin(v) / v;
            };
            return sinc(x) * sinc(x / 3.0);
        }
    }
    return 0.0;
}

static double filterSupport(Filter f) { return f == Filter::Box ? 0.5 : (f == Filter::Bicubic ? 2.0 : 3.0); }

struct Coeffs {
    int ksize = 0;
    std::vector<int> bounds;  // xmin, count per output position
    std::vector<double> kk;   // ksize per output position
};

// ImagingResample precompute_coeffs.
static Coeffs precompute(int inSize, int outSize, Filter f) {
    Coeffs c;
    const double scale = static_cast<double>(inSize) / outSize;
    const double filterscale = scale < 1.0 ? 1.0 : scale;
    const double support = filterSupport(f) * filterscale;
    c.ksize = static_cast<int>(std::ceil(support)) * 2 + 1;
    c.bounds.resize(static_cast<size_t>(outSize) * 2);
    c.kk.assign(static_cast<size_t>(outSize) * c.ksize, 0.0);
    const double ss = 1.0 / filterscale;
    for (int xx = 0; xx < outSize; ++xx) {
        const double center = (xx + 0.5) * scale;
        int xmin = static_cast<int>(center - support + 0.5);
        if (xmin < 0) xmin = 0;
        int xmax = static_cast<int>(center + support + 0.5);
        if (xmax > inSize) xmax = inSize;
        xmax -= xmin;
        double* k = &c.kk[static_cast<size_t>(xx) * c.ksize];
        double ww = 0.0;
        for (int x = 0; x < xmax; ++x) {
            const double w = filterValue(f, (x + xmin - center + 0.5) * ss);
            k[x] = w;
            ww += w;
        }
        if (ww != 0.0)
            for (int x = 0; x < xmax; ++x) k[x] /= ww;
        c.bounds[static_cast<size_t>(xx) * 2] = xmin;
        c.bounds[static_cast<size_t>(xx) * 2 + 1] = xmax;
    }
    return c;
}

static const int kPrecisionBits = 32 - 8 - 2;

static inline uint8_t clip8(int v) {
    v >>= kPrecisionBits;
    return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
}

static std::vector<int> toFixed(const Coeffs& c) {
    std::vector<int> out(c.kk.size());
    for (size_t i = 0; i < out.size(); ++i) {
        const double k = c.kk[i];
        out[i] = static_cast<int>(k < 0 ? -0.5 + k * (1 << kPrecisionBits) : 0.5 + k * (1 << kPrecisionBits));
    }
    return out;
}

Image pilResize(const Image& src, int ow, int oh, Filter f) {
    if (ow == src.w && oh == src.h) return src;
    Image tmp;
    const Image* in = &src;
    if (ow != src.w) {
        const Coeffs c = precompute(src.w, ow, f);
        const std::vector<int> kk = toFixed(c);
        tmp.w = ow;
        tmp.h = src.h;
        tmp.hasAlpha = src.hasAlpha;
        tmp.px.resize(static_cast<size_t>(ow) * src.h * 4);
        for (int y = 0; y < src.h; ++y) {
            const uint8_t* s = &src.px[static_cast<size_t>(y) * src.w * 4];
            uint8_t* d = &tmp.px[static_cast<size_t>(y) * ow * 4];
            for (int xx = 0; xx < ow; ++xx) {
                const int xmin = c.bounds[static_cast<size_t>(xx) * 2], cnt = c.bounds[static_cast<size_t>(xx) * 2 + 1];
                const int* k = &kk[static_cast<size_t>(xx) * c.ksize];
                int s0 = 1 << (kPrecisionBits - 1), s1 = s0, s2 = s0, s3 = s0;
                for (int x = 0; x < cnt; ++x) {
                    const uint8_t* p = s + static_cast<size_t>(x + xmin) * 4;
                    s0 += p[0] * k[x];
                    s1 += p[1] * k[x];
                    s2 += p[2] * k[x];
                    s3 += p[3] * k[x];
                }
                d[xx * 4] = clip8(s0);
                d[xx * 4 + 1] = clip8(s1);
                d[xx * 4 + 2] = clip8(s2);
                d[xx * 4 + 3] = clip8(s3);
            }
        }
        in = &tmp;
    }
    if (oh == in->h) return *in;
    const Coeffs c = precompute(in->h, oh, f);
    const std::vector<int> kk = toFixed(c);
    Image out;
    out.w = ow;
    out.h = oh;
    out.hasAlpha = src.hasAlpha;
    out.px.resize(static_cast<size_t>(ow) * oh * 4);
    std::vector<int> acc(static_cast<size_t>(ow) * 4);
    for (int yy = 0; yy < oh; ++yy) {
        const int ymin = c.bounds[static_cast<size_t>(yy) * 2], cnt = c.bounds[static_cast<size_t>(yy) * 2 + 1];
        const int* k = &kk[static_cast<size_t>(yy) * c.ksize];
        std::fill(acc.begin(), acc.end(), 1 << (kPrecisionBits - 1));
        for (int y = 0; y < cnt; ++y) {
            const uint8_t* s = &in->px[static_cast<size_t>(y + ymin) * ow * 4];
            const int kv = k[y];
            for (size_t i = 0, n = acc.size(); i < n; ++i) acc[i] += s[i] * kv;
        }
        uint8_t* d = &out.px[static_cast<size_t>(yy) * ow * 4];
        for (size_t i = 0, n = acc.size(); i < n; ++i) d[i] = clip8(acc[i]);
    }
    return out;
}

Plane pilResizeF(const Plane& src, int ow, int oh, Filter f) {
    if (ow == src.w && oh == src.h) return src;
    Plane tmp;
    const Plane* in = &src;
    if (ow != src.w) {
        const Coeffs c = precompute(src.w, ow, f);
        tmp = Plane(ow, src.h);
        for (int y = 0; y < src.h; ++y) {
            const float* s = &src.v[static_cast<size_t>(y) * src.w];
            float* d = &tmp.v[static_cast<size_t>(y) * ow];
            for (int xx = 0; xx < ow; ++xx) {
                const int xmin = c.bounds[static_cast<size_t>(xx) * 2], cnt = c.bounds[static_cast<size_t>(xx) * 2 + 1];
                const double* k = &c.kk[static_cast<size_t>(xx) * c.ksize];
                double ss = 0.0;
                for (int x = 0; x < cnt; ++x) ss += s[x + xmin] * k[x];
                d[xx] = static_cast<float>(ss);
            }
        }
        in = &tmp;
    }
    if (oh == in->h) return *in;
    const Coeffs c = precompute(in->h, oh, f);
    Plane out(ow, oh);
    std::vector<double> acc(static_cast<size_t>(ow));
    for (int yy = 0; yy < oh; ++yy) {
        const int ymin = c.bounds[static_cast<size_t>(yy) * 2], cnt = c.bounds[static_cast<size_t>(yy) * 2 + 1];
        const double* k = &c.kk[static_cast<size_t>(yy) * c.ksize];
        std::fill(acc.begin(), acc.end(), 0.0);
        for (int y = 0; y < cnt; ++y) {
            const float* s = &in->v[static_cast<size_t>(y + ymin) * ow];
            const double kv = k[y];
            for (int x = 0; x < ow; ++x) acc[x] += s[x] * kv;
        }
        float* d = &out.v[static_cast<size_t>(yy) * ow];
        for (int x = 0; x < ow; ++x) d[x] = static_cast<float>(acc[x]);
    }
    return out;
}

// One extended box blur pass over a line of `n` samples with stride `stride` (BoxBlur.c):
// out[x] = (ww * sum(in[x-r .. x+r]) + fw * (in[x-r-1] + in[x+r+1]) + 2^23) >> 24, edges clamped.
static void boxLine(const uint8_t* in, uint8_t* out, int n, int stride, int radius, uint32_t ww, uint32_t fw,
                    std::vector<uint32_t>& prefix) {
    prefix.resize(static_cast<size_t>(n) + 1);
    prefix[0] = 0;
    for (int i = 0; i < n; ++i) prefix[static_cast<size_t>(i) + 1] = prefix[static_cast<size_t>(i)] + in[static_cast<size_t>(i) * stride];
    const uint32_t first = in[0], last = in[static_cast<size_t>(n - 1) * stride];
    for (int x = 0; x < n; ++x) {
        const int lo = x - radius, hi = x + radius;
        const int clo = lo < 0 ? 0 : lo, chi = hi > n - 1 ? n - 1 : hi;
        uint32_t acc = 0;
        if (chi >= clo) acc = prefix[static_cast<size_t>(chi) + 1] - prefix[static_cast<size_t>(clo)];
        if (lo < 0) acc += first * static_cast<uint32_t>(std::min(-lo, radius * 2 + 1));
        if (hi > n - 1) acc += last * static_cast<uint32_t>(std::min(hi - (n - 1), radius * 2 + 1));
        const int fl = lo - 1 < 0 ? 0 : (lo - 1 > n - 1 ? n - 1 : lo - 1);
        const int fr = hi + 1 > n - 1 ? n - 1 : hi + 1;
        const uint32_t bulk = acc * ww + (in[static_cast<size_t>(fl) * stride] + in[static_cast<size_t>(fr) * stride]) * fw;
        out[static_cast<size_t>(x) * stride] = static_cast<uint8_t>((bulk + (1u << 23)) >> 24);
    }
}

Image pilGaussianBlur(const Image& src, float radius) {
    const int passes = 3;
    // _gaussian_blur_radius
    const float sigma2 = radius * radius / passes;
    const float L = std::sqrt(12.0f * sigma2 + 1.0f);
    const float l = std::floor((L - 1.0f) / 2.0f);
    float a = (2 * l + 1) * (l * (l + 1) - 3 * sigma2);
    a /= 6 * (sigma2 - (l + 1) * (l + 1));
    const float boxRadius = l + a;
    const int ir = static_cast<int>(boxRadius);
    const uint32_t ww = static_cast<uint32_t>((1 << 24) / (boxRadius * 2 + 1));
    const uint32_t fw = ((1u << 24) - static_cast<uint32_t>(ir * 2 + 1) * ww) / 2;

    Image out = src;
    std::vector<uint32_t> prefix;
    std::vector<uint8_t> line(static_cast<size_t>(std::max(src.w, src.h))), line2(line.size());
    for (int axis = 0; axis < 2; ++axis) {
        const int n = axis == 0 ? src.w : src.h;
        const int lines = axis == 0 ? src.h : src.w;
        const size_t stride = axis == 0 ? 4 : static_cast<size_t>(src.w) * 4;
        for (int li = 0; li < lines; ++li)
            for (int c = 0; c < 4; ++c) {
                uint8_t* base = &out.px[(axis == 0 ? static_cast<size_t>(li) * src.w * 4 : static_cast<size_t>(li) * 4) + c];
                for (int i = 0; i < n; ++i) line[static_cast<size_t>(i)] = base[static_cast<size_t>(i) * stride];
                for (int p = 0; p < passes; ++p) {
                    boxLine(line.data(), line2.data(), n, 1, ir, ww, fw, prefix);
                    line.swap(line2);
                }
                for (int i = 0; i < n; ++i) base[static_cast<size_t>(i) * stride] = line[static_cast<size_t>(i)];
            }
    }
    return out;
}

// ----------------------------------------------------------------------------------------- scipy
static inline int wrapIndex(int i, int n) {
    i %= n;
    return i < 0 ? i + n : i;
}

// Correlates every row (axis 1) or column (axis 0) with a symmetric kernel of radius r, wrapped.
static Plane correlateWrap(const Plane& src, const std::vector<float>& k, int axis) {
    const int r = static_cast<int>(k.size() / 2);
    Plane out(src.w, src.h, 0.0f);
    if (axis == 1) {
        std::vector<float> ext(static_cast<size_t>(src.w) + 2 * static_cast<size_t>(r));
        for (int y = 0; y < src.h; ++y) {
            const float* s = &src.v[static_cast<size_t>(y) * src.w];
            for (int i = 0; i < src.w + 2 * r; ++i) ext[static_cast<size_t>(i)] = s[wrapIndex(i - r, src.w)];
            float* d = &out.v[static_cast<size_t>(y) * src.w];
            for (int j = 0; j < 2 * r + 1; ++j) {
                const float kv = k[static_cast<size_t>(j)];
                const float* e = &ext[static_cast<size_t>(j)];
                for (int x = 0; x < src.w; ++x) d[x] += kv * e[x];
            }
        }
    } else {
        for (int y = 0; y < src.h; ++y) {
            float* d = &out.v[static_cast<size_t>(y) * src.w];
            for (int j = 0; j < 2 * r + 1; ++j) {
                const float kv = k[static_cast<size_t>(j)];
                const float* s = &src.v[static_cast<size_t>(wrapIndex(y + j - r, src.h)) * src.w];
                for (int x = 0; x < src.w; ++x) d[x] += kv * s[x];
            }
        }
    }
    return out;
}

Plane ndGauss(const Plane& src, double sigma) {
    const int r = static_cast<int>(4.0 * sigma + 0.5);
    if (r <= 0) return src;
    std::vector<double> kd(static_cast<size_t>(2 * r + 1));
    double sum = 0.0;
    for (int i = -r; i <= r; ++i) {
        kd[static_cast<size_t>(i + r)] = detExp(-0.5 * i * i / (sigma * sigma));
        sum += kd[static_cast<size_t>(i + r)];
    }
    std::vector<float> k(kd.size());
    for (size_t i = 0; i < k.size(); ++i) k[i] = static_cast<float>(kd[i] / sum);
    return correlateWrap(correlateWrap(src, k, 0), k, 1);
}

Plane ndSobel(const Plane& src, int axis) {
    Plane d(src.w, src.h), out(src.w, src.h);
    for (int y = 0; y < src.h; ++y)
        for (int x = 0; x < src.w; ++x) {
            if (axis == 1)
                d.at(x, y) = src.at(wrapIndex(x + 1, src.w), y) - src.at(wrapIndex(x - 1, src.w), y);
            else
                d.at(x, y) = src.at(x, wrapIndex(y + 1, src.h)) - src.at(x, wrapIndex(y - 1, src.h));
        }
    for (int y = 0; y < src.h; ++y)
        for (int x = 0; x < src.w; ++x) {
            if (axis == 1)
                out.at(x, y) = d.at(x, wrapIndex(y - 1, src.h)) + 2.0f * d.at(x, y) + d.at(x, wrapIndex(y + 1, src.h));
            else
                out.at(x, y) = d.at(wrapIndex(x - 1, src.w), y) + 2.0f * d.at(x, y) + d.at(wrapIndex(x + 1, src.w), y);
        }
    return out;
}

static Plane minMaxFilter(const Plane& src, int size, bool takeMax) {
    const int r = size / 2;
    Plane tmp(src.w, src.h), out(src.w, src.h);
    for (int y = 0; y < src.h; ++y)
        for (int x = 0; x < src.w; ++x) {
            float m = src.at(x, y);
            for (int j = -r; j <= r; ++j) {
                const float v = src.at(wrapIndex(x + j, src.w), y);
                m = takeMax ? std::max(m, v) : std::min(m, v);
            }
            tmp.at(x, y) = m;
        }
    for (int y = 0; y < src.h; ++y)
        for (int x = 0; x < src.w; ++x) {
            float m = tmp.at(x, y);
            for (int j = -r; j <= r; ++j) {
                const float v = tmp.at(x, wrapIndex(y + j, src.h));
                m = takeMax ? std::max(m, v) : std::min(m, v);
            }
            out.at(x, y) = m;
        }
    return out;
}

Plane ndGreyClosing(const Plane& src, int size) { return minMaxFilter(minMaxFilter(src, size, true), size, false); }
Plane ndGreyOpening(const Plane& src, int size) { return minMaxFilter(minMaxFilter(src, size, false), size, true); }

// Felzenszwalb & Huttenlocher 1D squared distance transform.
static void dt1d(const float* f, int n, float* d, std::vector<int>& v, std::vector<float>& z) {
    const float INF = 1e20f;
    int k = 0;
    v[0] = 0;
    z[0] = -INF;
    z[1] = INF;
    for (int q = 1; q < n; ++q) {
        float s;
        for (;;) {
            const int p = v[static_cast<size_t>(k)];
            s = ((f[q] + static_cast<float>(q) * q) - (f[p] + static_cast<float>(p) * p)) / (2.0f * q - 2.0f * p);
            if (s <= z[static_cast<size_t>(k)] && k > 0)
                --k;
            else
                break;
        }
        ++k;
        v[static_cast<size_t>(k)] = q;
        z[static_cast<size_t>(k)] = s;
        z[static_cast<size_t>(k) + 1] = INF;
    }
    k = 0;
    for (int q = 0; q < n; ++q) {
        while (z[static_cast<size_t>(k) + 1] < q) ++k;
        const int p = v[static_cast<size_t>(k)];
        d[q] = static_cast<float>(q - p) * (q - p) + f[p];
    }
}

Plane edtWrapped(const std::vector<uint8_t>& mask, int w, int h, int pad) {
    const int pw = w + 2 * pad, ph = h + 2 * pad;
    const float BIG = 1e12f;
    std::vector<float> g(static_cast<size_t>(pw) * ph);
    for (int y = 0; y < ph; ++y) {
        const int sy = wrapIndex(y - pad, h);
        for (int x = 0; x < pw; ++x) g[static_cast<size_t>(y) * pw + x] = mask[static_cast<size_t>(sy) * w + wrapIndex(x - pad, w)] ? BIG : 0.0f;
    }
    const int m = std::max(pw, ph);
    std::vector<int> v(static_cast<size_t>(m));
    std::vector<float> z(static_cast<size_t>(m) + 1), f(static_cast<size_t>(m)), d(static_cast<size_t>(m));
    for (int x = 0; x < pw; ++x) {
        for (int y = 0; y < ph; ++y) f[static_cast<size_t>(y)] = g[static_cast<size_t>(y) * pw + x];
        dt1d(f.data(), ph, d.data(), v, z);
        for (int y = 0; y < ph; ++y) g[static_cast<size_t>(y) * pw + x] = d[static_cast<size_t>(y)];
    }
    Plane out(w, h);
    for (int y = pad; y < pad + h; ++y) {
        dt1d(&g[static_cast<size_t>(y) * pw], pw, d.data(), v, z);
        for (int x = 0; x < w; ++x) out.at(x, y - pad) = std::sqrt(d[static_cast<size_t>(x + pad)]);
    }
    return out;
}

double percentile(std::vector<float>& values, double pct) {
    if (values.empty()) return 0.0;
    const double pos = pct / 100.0 * static_cast<double>(values.size() - 1);
    const size_t lo = static_cast<size_t>(std::floor(pos));
    const size_t hi = std::min(lo + 1, values.size() - 1);
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(lo), values.end());
    const double a = values[lo];
    double b = a;
    if (hi != lo) b = *std::min_element(values.begin() + static_cast<std::ptrdiff_t>(lo) + 1, values.end());
    return a + (b - a) * (pos - static_cast<double>(lo));
}

}  // namespace gx
