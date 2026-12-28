# Licenses

## gxremaster

Part of GeneralsX Modern, GPL-3.0 like the rest of the repository. The tool ships with the mod.
What it writes (`generalsx_hd_*.big`) is derived from the player's own game files and must never
be distributed.

## Vendored code (`third_party/`)

| File | Version | License | Upstream |
| --- | --- | --- | --- |
| `stb_image.h` | 2.30 | MIT or public domain (Unlicense), at your choice | https://github.com/nothings/stb |
| `stb_image_write.h` | 1.16 | MIT or public domain (Unlicense), at your choice | https://github.com/nothings/stb |
| `stb_dxt.h` | 1.12 | MIT or public domain (Unlicense), at your choice | https://github.com/nothings/stb |

The full license text is at the end of each header. Both choices are compatible with GPL-3.0.

## Ported algorithms (no code copied)

`src/filters.cpp` re-implements, from their documented behaviour, the few image operations the
Python pipeline (`scripts/tooling/hdassets/hdassets.py`) called in Pillow (resize, GaussianBlur;
HPND license) and SciPy `ndimage` (Gaussian, Sobel, grey morphology, distance transform; BSD-3-Clause),
so both pipelines give the same numbers. The 1D distance transform follows Felzenszwalb and
Huttenlocher, "Distance Transforms of Sampled Functions" (2012).

## Not vendored: the AI upscaler

`gxremaster --upscaler <path>` runs an external `realesrgan-ncnn-vulkan`. It is not in this
repository; the installers fetch or bundle it:

- Release: `realesrgan-ncnn-vulkan-20220424` from https://github.com/xinntao/Real-ESRGAN/releases/tag/v0.2.5.0
  (`realesrgan-ncnn-vulkan-20220424-macos.zip` universal x86_64 + arm64, `-ubuntu.zip` x86_64,
  `-windows.zip` x86_64). Only `realesrgan-ncnn-vulkan[.exe]` (plus the `vcomp*.dll` files on Windows)
  and `models/realesrgan-x4plus.{param,bin}` are needed.
- Code: MIT (https://github.com/xinntao/Real-ESRGAN-ncnn-vulkan). It links ncnn (BSD-3-Clause) and,
  on macOS, MoltenVK (Apache-2.0).
- Models: BSD-3-Clause (https://github.com/xinntao/Real-ESRGAN).

Ship those license texts next to the binary when it is bundled.
