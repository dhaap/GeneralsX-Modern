// GeneralsX @feature dhaap 27/12/2026 gxremaster: "<base>_nrm.dds" and "<base>_rma.dds" sidecars.
// Port of hdassets.py normal_map_v2 / rma_map (same constants; read by ModernNormalMaps / ModernPBRMaps).
#pragma once

#include <string>

#include "image.h"

namespace gx {

const int kNormalMaxDim = 1024;
const int kRmaMaxDim = 512;

// albedo: the original texture. day: optional day variant of a night texture (same size), used as
// the source when the texture really is darker. Returns an opaque RGB image (alpha = 255).
Image makeNormalMap(const Image& albedo, const Image* day);
// cls: "vehicle" / "infantry" / "static" / "other".
Image makeRmaMap(const Image& albedo, const Image* day, const std::string& cls);

}  // namespace gx
