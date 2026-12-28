# gxremaster

Remasters the player's **own** Zero Hour textures on the player's **own** machine: AI-upscaled model
textures, generated normal maps and roughness / metal / AO maps, packed into `generalsx_hd_*.big` for
GeneralsX Modern (`ModernNormalMaps`, `ModernPBRMaps`, HD textures).

It is a standalone C++17 port of the developer pipeline `scripts/tooling/hdassets/hdassets.py` with no
Python, ImageMagick or engine dependency, so the installers can run it as a "remaster" step.

**Legal:** the tool ships. What it writes is derived from the game files and must never be
distributed. The game archives are only opened read-only, and nothing is written into `--game`.

## Build

```sh
cmake -S Tools/GXRemaster -B build/remaster -DCMAKE_BUILD_TYPE=Release
cmake --build build/remaster
```

One executable, `gxremaster`, statically linked with MinGW. Third-party code: three stb headers in
`third_party/` (see `LICENSES.md`). Tested compilers: Apple clang 17 (macOS arm64), GCC 13 (Linux
x86_64), MinGW-w64 GCC 13 i686 (posix threads).

## Use

```sh
gxremaster --game <game folder> --out <folder the mod runs from> \
           [--upscaler <path to realesrgan-ncnn-vulkan>] \
           [--quality fast|balanced|full] [--only units|buildings|all] [--resume] [--deterministic]
gxremaster --game <game folder> --estimate [--quality ...] [--only ...] [--upscaler ...]
```

- `--game`: folder with `TexturesZH.big`, `INIZH.big`, ... and `ZH_Generals/` (file names are matched
  without regard to case). Our own `generalsx*.big` are never read.
- `--generals <folder>`: where the base Generals archives are, when not in `<game>/ZH_Generals`.
- `--out`: receives `generalsx_hd_textures.big`, `generalsx_hd_normals.big`, `generalsx_hd_rma.big`
  and, with `--quality full`, `generalsx_hd_terrain.big`, each with a `.manifest.txt`. The engine mounts every `generalsx*.big`
  after the retail archives. An archive that would pass 1.9 GB is split into `<name>_2.big`, ...
  (BIG offsets are 32 bit). `--out` may not be the game folder unless `--in-place` is given.
- `--upscaler`: `realesrgan-ncnn-vulkan` with `models/realesrgan-x4plus.{param,bin}` beside it (or
  `--models <dir>`). Needs a Vulkan GPU. Without it, or when it does not run, the built-in resampler
  (Lanczos x4, mild unsharp mask, same back-projection) is used and the `SUMMARY` line says
  `upscaler=builtin`. Normal and material maps never need the upscaler.
- `--deterministic`: never use the AI upscaler. Everything is then computed by the tool itself and the
  result is the same bit for bit on every run and platform (see "Reproducible results").
- `--resume`: continue an interrupted run. Finished results live in `<out>/gxremaster_work/`
  (`state.txt` plus numbered blobs) until their archive is written; the folder is removed at the end.
  Without `--resume` a previous state is discarded.
- `--only`: `units` = vehicles, aircraft and infantry (`av* nv* uv* cv* ai* ni* ui* ci*`), `buildings` =
  every other model texture (structures, props, roads), `all` = both plus terrain where the preset has it.

### Quality presets

| Preset | Units | Buildings, props, roads | Terrain | Normal + material maps |
| --- | --- | --- | --- | --- |
| `fast` | 4x | unchanged | unchanged | all |
| `balanced` (default) | 4x | 2x | unchanged | all |
| `full` | 4x | 4x (cap 2048 px) | 4x | all |

`full` is what `hdassets.py run` produces. The AI time depends on the source megapixels only, so
`balanced` is not faster than `full` without terrain; it is a quarter of the disk and video memory for
the buildings, which is what the 32-bit Windows build needs. Terrain can only be exactly 4x (64 px cells
become the 256 px cells the engine detects), so it is either `full` or untouched.

Measured on an M3 Pro (18 GB, 10 worker threads). `fast` is a complete measured run; `balanced` and
`full` are extrapolated from the measured rate (15.5 s of upscaler per source megapixel, 16.9 s in
total with the blend and the encode; a 90 texture building sample took 89 s as 2x and 90 s as 4x):

| Preset | Upscaled textures | Source Mpx | Time, AI upscaler | Time, built-in | Output |
| --- | --- | --- | --- | --- | --- |
| `fast` | 479 | 27.5 | 7 min 44 s (measured) | about 1 min | 0.87 GB |
| `balanced` | 6215 | 396 | about 1 h 50 min | 6 min 17 s (measured) | 2.3 GB |
| `full` | 6449 | 414 | about 1 h 55 min | about 8 min | 7.4 GB |

Normal and material maps for all 5964 model textures are 19 s and 0.48 GB of that (the Python needs
about 200 s). Sizes are exact (`--estimate`).

### Output for a GUI

Plain lines on stdout, flushed one by one:

```
INFO <text>            WARN <text>
PROGRESS <done> <total> <eta_seconds> <current name>
ESTIMATE items=.. upscale_textures=.. sidecar_maps=.. source_megapixels=.. output_megapixels=.. seconds=.. bytes=.. upscaler=ai|builtin quality=.. only=..
SUMMARY status=ok|failed items=.. failed=.. upscaled_ai=.. upscaled_builtin=.. upscaler=ai|builtin|mixed files=.. bytes=.. seconds=.. upscaler_seconds=.. gate_fallback=.. gate_rejected=..
```

`ERROR <text>` goes to stderr. Exit codes: `0` ok, `1` finished but some textures failed (they keep the
original), `2` bad arguments, `3` game files not found, `4` cannot write the output (disk full: free
space and run again with `--resume`).

`--estimate` does no work. With `--upscaler` it runs the upscaler on eight small synthetic images
(about 10 s) to see whether it works here and how fast it is; without it the time is a constant-rate
guess for an M3 Pro class machine. `bytes` is exact.

Disk: the scratch folder holds the finished, compressed results of the archive being built (deleted
when that archive is written) plus one batch of upscaler PNGs (at most ~48 output megapixels). Peak
use is about the output size plus the largest archive (finished archives are not kept twice). The tool stops early when the disk is too small.

## Reproducible results

Everything the tool computes itself gives the same bytes for the same input: texture selection and
classification, the built-in resampler, DXT encoding and mip chains, normal maps, material maps, TGA
and BIG writing (entries sorted by lower-case name, no timestamps, no random numbers). Results do not
depend on the thread count: every texture is computed on its own, and the archive order is sorted.
The build disables fused multiply-add and fast-math (`-ffp-contract=off`, SSE2 on 32-bit x86), and
`exp` / `sin` / `tanh` are implemented in the tool because the C library versions differ in the last
bit between platforms. Checked: `--jobs 10`, `3` and `1` give identical SHA-256 for all archives and
manifests, and so do the macOS arm64 (clang) and Linux x86_64 (GCC) builds.

The external AI upscaler is the one stage that may differ between GPUs and drivers. It is isolated:

- `--deterministic` leaves it out, so the whole result is reproducible everywhere;
- the manifest records for every texture which path produced it (`ai`, `builtin`, `cpu` for the maps);
- on one machine it was bit-stable in our test (two runs of 104 textures on an M3 Pro: identical).

### Quality gate

No upscaled texture is packed unchecked. The result is box-reduced to the source size and compared
with the source in integer maths, twice: the raw upscaler output against its input (loose limits, the
AI model legitimately lowers contrast), and the finished texture against the original (tight). It is
rejected on a mean luma difference or a colour-channel shift above the limit (black, magenta, garbage),
on lost contrast (flat output), on a wrong size, on cut-out alpha texels flipping (more than 1%) and
on a change of the mean coverage of smooth alpha. A rejected AI result is redone with the built-in
resampler (`gate_fallback`); a texture that fails there too is left out and the game keeps the
original (`gate_rejected`, exit code 1). On the retail files the gate rejected nothing in our runs (all
6215 textures with the built-in resampler, 583 with the AI upscaler), and it rejected every texture of
test upscalers that returned black, magenta or inverted images.

### Manifest

`generalsx_hd_<group>.manifest.txt` is written beside each archive: the SHA-256 of the archive file(s),
then one tab-separated line per texture, sorted: output name, output bytes, output SHA-256, path
(`ai` / `builtin` / `cpu`), source archive, source name, source bytes, source SHA-256. It has no
timestamps or machine data, so a manifest from a known-good run can be compared line by line with a
player's (the retail archives are the same for everyone; `ai` lines may differ between GPUs).

## What it does, and where it differs from hdassets.py

Same as the Python pipeline (checked numerically, see below):

- effective texture per name: DDS before TGA, Zero Hour over `ZH_Generals/`, and the larger-file rule
  of `W3DFileSystem::reprioritizeTexturesBySize`;
- classification (`model`, `terrain`, `road`, `water`, `fx` processed; `ui`, `tiny`, `zhc`, `code`,
  `tree`, `normal`, `large` skipped) with the same INI parsing (MappedImages, ParticleSystem, Roads,
  Water, Weather, Terrain);
- upscale: Real-ESRGAN `realesrgan-x4plus` on RGB, colour edge-padded into transparent texels first,
  tiling textures wrap-padded by 8 px, detail blend with 3 back-projection steps, alpha by Lanczos
  (re-thresholded at 128 when it is binary); house-colour `zhc*` textures are never touched;
- output: DXT1 without meaningful alpha, else DXT5, full mip chain, legacy 124-byte header; terrain as
  uncompressed TGA with the original row order;
- `_nrm.dds` (v2 height model, cap 1024 px) and `_rma.dds` (cap 512 px) sidecars with the same constants.

Differences:

- **DXT encoder**: stb_dxt (high quality mode) and box-filtered mips instead of ImageMagick's
  cluster fit. Same sizes and formats, slightly different block choices.
- **Hard-coded texture list** (`code` category): the Python scans the engine source at run time; the
  tool carries the list in `src/code_textures.inc`. Regenerate it with
  `python3 Tools/GXRemaster/tools/gen_code_textures.py` when the engine starts naming new textures.
- **Groups**: `water` and `fx` are classified but not processed by default (they are not part of the
  shipped feature set); `--groups textures,terrain,normals,rma,water,fx` enables them.
- **Not ported**: `mapuse`, `install` / `uninstall`, `status`, the v1 normal algorithm, `--blend esrgan`,
  `--detail`, `--max-dim`, `terrainmats.py`.
- Terrain sheets stored as DDS would be skipped (the Python would write a TGA under a `.dds` name);
  the retail archives have none.

- `exp` / `tanh` come from the tool's own implementation, so a few texels of a normal map can differ
  from the Python by one 8-bit step (see below).

Checked against the Python outputs on the developer's machine: the same 7219 effective textures with
the same category, alpha kind, output size and format for all but 3 (three `ex*` effect textures that
the engine source has started to name since the Python table was written; they are `code` now). The
full normal and material archives have the same 5964 files and the same byte size as the Python ones.
Before DXT compression the maps differ from the Python by at most one 8-bit step, and upscaled
textures, alpha handling and terrain TGA files are bit-identical (same upscaler output). After
compression the two encoders differ by about as much as each differs from its own input (PSNR 38 dB
on the 234 vehicle textures, SSIM 0.986).

Debug aids: `GXREMASTER_DUMP_DIR=<folder>` writes every result as a PNG before DXT compression,
`GXREMASTER_GATE_LOG=1` prints the quality gate's numbers for every texture on stderr,
`GXREMASTER_MAX_BIG_MB=<n>` lowers the archive split size (to test the split).
