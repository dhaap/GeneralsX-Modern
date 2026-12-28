// GeneralsX @feature dhaap 27/12/2026 gxremaster: image filters. Two families, kept apart on purpose:
//  - "pil*": ports of the Pillow operations hdassets.py uses on 8-bit images (resize, GaussianBlur),
//    with the same fixed-point rounding, so the upscale blend matches the Python pipeline;
//  - "nd*": ports of the scipy.ndimage operations (wrap mode) used for the normal / RMA maps.
#pragma once

#include <cmath>
#include <vector>

#include "image.h"

namespace gx {

struct Plane {
    int w = 0, h = 0;
    std::vector<float> v;
    Plane() {}
    Plane(int width, int height, float fill = 0.0f) : w(width), h(height), v(static_cast<size_t>(width) * height, fill) {}
    float& at(int x, int y) { return v[static_cast<size_t>(y) * w + x]; }
    float at(int x, int y) const { return v[static_cast<size_t>(y) * w + x]; }
};

enum class Filter { Box, Bicubic, Lanczos };

// Image.resize(size, filter) for 8-bit images (all four channels independently).
Image pilResize(const Image& src, int ow, int oh, Filter f);
// Image.resize for mode "F" (32-bit float) planes.
Plane pilResizeF(const Plane& src, int ow, int oh, Filter f);
// ImageFilter.GaussianBlur(radius): three extended box blurs per axis, 8-bit rounding per pass.
Image pilGaussianBlur(const Image& src, float radius);

// scipy.ndimage.gaussian_filter(x, sigma, mode="wrap") (truncate = 4 sigma).
Plane ndGauss(const Plane& src, double sigma);
// scipy.ndimage.sobel(x, axis, mode="wrap"): axis 1 = d/dx, axis 0 = d/dy.
Plane ndSobel(const Plane& src, int axis);
// grey_closing / grey_opening with a flat size x size footprint, mode="wrap".
Plane ndGreyClosing(const Plane& src, int size);
Plane ndGreyOpening(const Plane& src, int size);
// distance_transform_edt of np.pad(mask, pad, mode="wrap"), cropped back: distance of every texel
// with mask != 0 to the nearest texel with mask == 0 (0 where mask == 0).
Plane edtWrapped(const std::vector<uint8_t>& mask, int w, int h, int pad);
// np.percentile(values, pct) (linear interpolation). values is reordered.
double percentile(std::vector<float>& values, double pct);

// exp / sin / tanh built from +, -, *, / and exact scaling only. The C library versions are not
// correctly rounded and differ between platforms in the last bit, which is enough to flip a rounded
// 8-bit texel; these give the same bits everywhere (the build disables FMA contraction and fast-math).
double detExp(double x);
double detSin(double x);
double detTanh(double x);
inline float detHypot(float x, float y) { return std::sqrt(x * x + y * y); }

inline float smoothstep(float e0, float e1, float x) {
    float t = (x - e0) / (e1 - e0);
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return t * t * (3.0f - 2.0f * t);
}

}  // namespace gx
