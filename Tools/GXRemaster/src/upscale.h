// GeneralsX @feature dhaap 27/12/2026 gxremaster: upscale helpers. Port of hdassets.py bleed_rgb /
// wrap_pad / blend_detail and the alpha handling of cmd_upscale.
#pragma once

#include <string>

#include "image.h"

namespace gx {

const int kWrapPad = 8;  // source pixels, for tiling textures (terrain, roads)

// Edge-pads colour into transparent texels (alpha < 8), keeping alpha: the black / key colour under
// them must not bleed across the alpha edge as a dark halo.
void bleedRgb(Image& img, int iters = 16);
Image wrapPad(const Image& img, int pad);

// The built-in stand-in for Real-ESRGAN: Lanczos x4 plus a mild unsharp mask.
Image builtinUpscale4x(const Image& src);

// src: prepared source (bled, wrap-padded when `wrapped`); up4: its 4x upscale (RGB used).
// Returns the final ow x oh texture: detail blend + back-projection, crop of the wrap padding,
// Lanczos to the planned size, alpha by Lanczos (re-thresholded at 128 when alphaKind is "binary").
Image finishUpscale(const Image& src, const Image& up4, bool wrapped, const std::string& alphaKind, int ow, int oh);

Image cropImage(const Image& img, int x0, int y0, int w, int h);

// Quality gate: box-reduces `result` to the size of `source` and compares the two (integer maths).
// Rejects (returns false, reason in `why`) on a mean absolute luma difference or a mean shift of any
// colour channel above the limits (this also catches black, magenta and garbage output), on a flat
// result (contrast lost: dark textures would otherwise pass a black output), on an output
// of the wrong shape, and on alpha changes: texels flipping across 128 for cut-out ("binary") alpha, a
// change of the mean coverage for smooth alpha. Pass alphaKind "none" to skip the alpha checks.
struct GateLimits {
    const char* name;
    double maxLumaDiff, maxColourShift, maxAlphaFlips, maxAlphaShift;
    int minContrastPercent;  // reduced result must keep this much of the source's luma deviation
};
// Raw upscaler output against its input: loose, the AI model legitimately lowers contrast.
const GateLimits kGateRaw = {"raw", 40.0, 30.0, 1.0, 255.0, 30};
// Finished texture against the original: tight, the back-projection keeps the reduced image equal.
const GateLimits kGateFinal = {"final", 20.0, 10.0, 0.01, 8.0, 60};
bool qualityGate(const Image& source, const Image& result, const std::string& alphaKind, const GateLimits& lim, std::string& why);

}  // namespace gx
