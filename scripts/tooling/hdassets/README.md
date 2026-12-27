# hdassets: HD texture pipeline (Phase 4)

Reproducible, resumable AI-upscale pipeline for the Zero Hour textures.

**Legal:** the outputs are derived from EA assets. They are for personal use only. Everything is
written under `build/hdassets/` (gitignored by `/build*`) and the runtime dir. Never commit it.
The original `.big` files are only opened read-only.

## Requirements

- python3 with Pillow and numpy (run with `python3 -I`)
- ImageMagick 7 `magick` (DDS writer)
- Real-ESRGAN ncnn-vulkan at `build/tools/realesrgan/realesrgan-ncnn-vulkan` (with `models/`)
- `--game-dir` (default `$GENERALSX_GAME_DIR` or `~/GeneralsX/GeneralsZH`) holding the retail
  `*.big` files plus `ZH_Generals/` (the base Generals archives).

## Stages

```sh
H="python3 -I scripts/tooling/hdassets/hdassets.py"
$H inventory      # extract .tga/.dds (+ INI) -> build/hdassets/src, inventory.csv
$H classify       # -> classify.csv (category, action, output size and format)
$H mapuse --map "Golden Oasis"   # optional: textures one map uses -> build/hdassets/lists/<map>.txt
$H run            # upscale + encode in batches of 256, deleting PNGs as it goes (resumable)
$H pack           # build/hdassets/out/generalsx_hd_<group>.big (textures, terrain, water, fx)
$H install [--groups textures,terrain]   # APFS clone into the runtime dir
$H uninstall      # remove generalsx_hd_*.big from the runtime dir
$H status
```

`classify` deletes the upscaled/encoded outputs of any texture whose plan changed (source file,
output size, format or path), so the skip-if-exists resumability never keeps stale outputs.
`upscale` and `encode` can also be run on their own. `--list FILE` (texture base names),
`--category a,b` and `--limit N` narrow the selection, and `--force` redoes outputs that
already exist.

## How it works

- **Effective file**: textures are matched the way the engine looks them up. `DDSFileClass` is
  tried before the TGA of the same base name, and ZH archives win over `ZH_Generals/`, except
  that `W3DFileSystem::reprioritizeTexturesBySize` lets a larger `ZH_Generals/Textures.big` file
  beat the same `Art/Textures` file in `TexturesZH.big` (481 textures). The
  `generalsx*.big` archives are mounted last with overwrite, so `generalsx_hd_*.big` overrides
  both the retail files and `generalsx.big` (`BIGFileSystem.cpp`).
- **Categories**:

  | Category | Action |
  | --- | --- |
  | `model` (units/buildings/props) | processed |
  | `terrain` (textures listed in Terrain.ini) | processed |
  | `road` (Roads.ini) | processed |
  | `water` (water, caustics, sky) | processed |
  | `fx` (ParticleSystem.ini / `EX*`, capped at 1024) | processed |
  | `ui` (MappedImages atlases, cameos, Window/English archives) | skipped: atlas coordinates are exact pixels |
  | `tiny` (<=32px) | skipped |
  | `zhc` (`ZHC*`) | skipped: house-colour palette lives in the top row and is recolored at load |
  | `code` (texture names hard-coded in the engine source) | skipped |
  | `tree` (non-terrain sheets in Art/Terrain, see Known issues) | skipped |

  The `_N` / `_S` / `_D` suffixes mean night, snow and damaged variants, not normal maps.
- **Upscale**: Real-ESRGAN `realesrgan-x4plus` runs on RGB only. Alpha is upscaled with Lanczos.
  Binary alpha (alpha-test or masks) is re-thresholded at 128, and smooth alpha (house-colour
  masks, blending) is kept smooth. Before upscaling, colour is edge-padded into fully
  transparent texels so the black/key colour under them cannot bleed across the alpha edge as a
  dark halo (straight, not premultiplied, alpha as the engine expects).
- **Detail blend** (default): x4plus "denoises", which drops contrast by 30-50% and shifts hue
  (grass gets darker). The output is therefore built as
  `gauss(lanczos(orig), s) + (esr - gauss(esr, s))`, followed by 3 back-projection iterations so
  that `box_down(out) == orig`. This keeps the colours and the mips the game samples at normal RTS
  zoom identical to the original, while the top levels carry the ESRGAN detail. `--blend esrgan`
  gives the raw model output instead.
- **Tiling**: terrain and road textures are wrap-padded by 8px before upscaling so they stay
  seamless.
- **Sizes**: everything is scaled 4x, with the max dimension capped at `--max-dim` (2048). Terrain
  is scaled exactly 4x with no cap: 64px cells become the 256px `TILE_PIXEL_EXTENT` cells.
  `ChooseTileGrid` then picks the native grid because the class tile count still matches.
- **Encode**:
  - DDS uses a legacy 124-byte header and a full mip chain. The format is DXT1 if the original
    has no meaningful alpha, else DXT5 (DXT3 originals become DXT5).
  - Headers are verified after every write.
  - Terrain is written as an uncompressed 24/32-bit TGA, because `WorldHeightMap` only reads TGA.
  - Outputs keep the original path and base name (`Art/Textures/x.dds`, `Art/Terrain/x.tga`).

## Normal map sidecars (Phase 5, `normals`)

`hdassets.py normals [--list lists/<map>.txt] [--civilian-only] [--algo v1|v2] [--force] [--jobs N]` writes
`<base>_nrm.dds` next to each model texture under `build/hdassets/enc/normals/Art/Textures/` (default: every `model`
texture of all factions plus model-like hard-coded names; skyboxes, muzzle flashes, light beams, UI/test sheets are
excluded). No Real-ESRGAN; CPU only (multiprocessing).
v2 height model (default): band-pass luminance (fine + medium + broad DoG, normalised per texture), fine detail
weighted by local contrast (flat paint and DXT noise stay flat), thin dark lines -> grooves and thin bright lines ->
ridges (top-hat), rounded plates from the distance to panel lines/strong edges (faded on busy textures), transparent
texels filled before filtering and written flat, night variants use the day albedo, slope strength normalised per
texture (90th percentile tilt) with a soft limit. Capped at 1024 px. v1 = pilot (Sobel of luminance, `--strength`).
Format, which `MeshLitPS` (`NORMAL_MAPS`) expects: tangent space, RGB = xyz * 0.5 + 0.5, R = +u, G = +v (image down,
D3D convention), B = out of the surface; DXT1, full mips, albedo size (max 1024).
Then `pack --groups normals` and `install --groups normals` (-> `generalsx_hd_normals.big`). Used only with
`ModernNormalMaps = yes`; textures without a sidecar get the in-shader procedural bump.
Pilot: 523 Golden Oasis textures (`--list lists/golden_oasis.txt`), 6 s, 24 MB.
Full v2 run (30/11/2026): 5964 textures, 101 s on 10 processes (M3 Pro), 237 MB.

## Costs (M3 Pro, measured in the pilot)

- Real-ESRGAN: ~15.5 s per source megapixel. The blend and back-projection add ~40%, and the
  DXT encode takes ~0.2 s per texture with 6 jobs.
- Full set: 6638 textures, ~415 source Mpx, about 3-3.5 h in total.
- Output: about 6 GB of DDS plus 0.9 GB of terrain TGA. The packed `.big` files are the same size
  again.
- Disk: you need about 15 GB free (enc + out; install uses an APFS clone, so it adds no space).

## Known issues

- **Tree sheets**: `W3DTreeBuffer` reads `Art/Terrain/<tree>.tga` through `countTiles(...,
  expectedTileCount=0)`. That treats an ambiguous HD sheet (e.g. 256px) as a legacy 4x4 grid, so
  those sheets are skipped. Fixing it needs an engine change: pass the expected count or prefer the
  native grid.
- **Little gain at default zoom**: at the default camera height, terrain texels are already about
  1:1 with screen pixels, so HD terrain shows little gain and the grass can look slightly softer.
  The gain is visible when zoomed in or at higher resolutions.
- **Over-sharpened grass**: x4plus can over-sharpen stochastic textures. Tune `--detail` (gain),
  or use `--blend esrgan` for comparison.
