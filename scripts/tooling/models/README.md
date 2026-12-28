# Rebuilt unit models (GeneralsX Modern)

> **Status (27/12/2026): the full-rebuild route is stopped.** After three rounds on one tank (new mesh, own atlas,
> baked textures) independent reviewers scored the rebuilt model equal to the original at the gameplay camera, at half
> a day or more of work per model. Everything here is kept as tooling / reference only; nothing in it is part of the
> shipped feature set. The models are improved instead on the ORIGINAL meshes, automatically and for all of them
> (`ModernMeshAO`, see `Core/Libraries/Source/WWVegas/WW3D2/meshmdlao.cpp`, and the derived maps of `Tools/GXRemaster`).
>
> The first pilot's outputs (`assets/generalsx-models/Art/W3D/nvbtmstr*.w3d`, `uvlitetank*.w3d`) and measured
> references (`units/nvbtmstr.ref.json`, `units/uvlitetank.ref.json`) were derived from the game's files and have been
> removed from the repository. To run those two unit scripts again, measure the references on your own machine
> (`measure.py <orig.w3d> <unit.ref.json>`); do not commit the result.

New, higher-detail meshes for the most seen units, built by scripts from parametric descriptions. A rebuilt model
drops in for the original W3D: same file name, hierarchy, bone and sub-object names, texture names and materials, and
in the first pilot (Battlemaster, Scorpion) every face is UV-mapped onto the player's ORIGINAL texture sheet; the
Crusader has its own atlas and textures baked on the player's machine (see "Own atlas" below). No original mesh or
texture is shipped.

| File | Purpose |
|---|---|
| `w3d.py` | W3D chunk reader / writer (lossless), decoders for mesh / hierarchy / HLOD |
| `test_roundtrip.py <dir>` | reads every W3D below a folder and checks that writing it back gives the same bytes |
| `measure.py <orig.w3d> <unit.ref.json>` | measures the interface of an original model: pivots, sub-objects, materials and the UV layout as "projectors" (plane + extent + affine map to texture space per flat patch). No geometry is stored |
| `kit.py` | modelling kit (`solid`, `box`, `prism`, `lathe`, `loft`, `belt`, `track`, `groove`, `bolts`, `radial`) and the W3D exporter (one or two levels of detail) |
| `units/<model>.py` + `units/<model>.ref.json` | one parametric description per model and its measured reference |
| `build_models.py` | builds every unit into `assets/generalsx-models/Art/W3D/` and packs `build/generalsx_models.big` |
| `preview.py`, `ortho.py` | software renders of any W3D (contact sheet, UV sheet, measuring views with a world grid); textures come from a folder of the player's own extracted textures |

## How it fits the engine

- **Team colour**: Zero Hour recolours (a) the vertex material of every mesh whose name starts with `HOUSECOLOR`
  and (b) textures whose name starts with `ZHC` (`W3DAssetManager::Recolor_Mesh`). The three pilot tanks use (a): the
  team-colour parts are separate `HOUSECOLORnn` sub-objects with `Housecolor2.tga`. The rebuilt models keep those
  sub-objects, their bones, texture and vertex material and only replace their geometry.
- **Treads**: `W3DTankDraw` scrolls the UV offset of sub-objects named `TREADS*` that use the linear-offset mapper
  (`UPerSec=` mapper args). `belt()` keeps u along the track at the original density, so the animation works as before.
- **Turret / recoil / muzzle / smoke bones**: the hierarchy is written from the measured pivots unchanged.
- **Damaged states**: each description lists its outputs; the `_D` model is the same mesh with the original damaged
  texture name.
- **ModernMeshSmoothing**: every mesh carries the user text `GXMODEL 1`; `MeshModelClass::apply_modern_smoothing`
  skips such meshes (they are already round).
- **Pack**: `generalsx*.big` archives are mounted last, so `generalsx_models.big` overrides the retail W3D files.

## Build

```bash
python3 scripts/tooling/models/build_models.py        # needs numpy only; prints the SHA-256 of every output
```

The build reads only the files in this folder (no game files, no Blender) and is deterministic: same bytes on every
run. Adding a unit: run `measure.py` on the player's original W3D, look at it with `ortho.py`, write `units/<model>.py`
against the grid, compare with `ortho.py` / `preview.py`, then check in the game.

## Own atlas + on-device texture bake (`bake.py`, pilot: Crusader)

The first pilot mapped the new faces onto the original 256 px sheet. That doubles detail (painted wheels on real
wheels) and shows paint that was never meant to be seen from the side. The Crusader (`units/avleopard.py`,
`BAKE = True`) therefore gets its own UV atlas and its own texture set, baked on the player's machine:

```bash
python3 scripts/tooling/models/bake.py --game ~/GeneralsX/GeneralsZH --out <pack dir> --big <dir>/generalsx_models.big
#   --no-hd   take the paint from the original 256 px sheet even when generalsx_hd_textures.big is installed
#   --size N  atlas size (default 2048: albedo at N, normal and roughness / metal / AO maps at N / 2)
```

| File | Purpose |
|---|---|
| `bake.py` | the tool: reads the original W3D and sheets from the game's .big files, checks the SHA-256 of the original model, measures it in memory (`measure.py`), builds both levels of detail, unwraps, bakes, writes W3D + DDS, packs |
| `atlas.py` | unwrap: one chart per flat face (with its bevels) or unrolled lathe wall, shelf packing at the largest texel density that fits; `map_like()` puts the far level of detail into the same charts |
| `texbake.py` | the surface generator: per-texel surface data, what is taken from the original sheet (tone, line mask, markings), height field, masks, albedo / normal / roughness-metal-AO layers, damaged state, tiling track sheet |
| `dds.py` | BIG reader, texture decode, DXT1 writer with mips (numpy, no external encoder) |

The surface is authored by our own code (`texbake.Bake.run`); the original sheet only supplies what carries the
identity of the unit, measured on the player's machine at bake time (`texbake.clean_sheet`):

- **Paint tone per place**: the original colours with thin dark outlines and thin painted highlights removed
  (morphological closing + opening, 0.5 % of the sheet) and smoothed. Broad things stay: lighter decks, darker
  flanks, darker panels, stains.
- **Where the original draws panel lines**: a mask of thin, clearly darker lines. It is not copied as paint: it
  becomes grooves in the height field (real normal-map relief, dark inside).
- **Markings** (`DECALS` in the unit description: rectangles of the original sheet): the original pixels, keyed out of
  the paint behind them, at their original place.
- **Louvres** (`GRILLES`: rectangle, bar count, dark share) are drawn anew as crisp openings with depth.

Every texel of the new atlas finds its place on the original by the closest point on the original mesh (distance +
2 x normal mismatch); where the original has no matching surface (more than 0.8 units away or facing elsewhere) the
texel takes the tone of its part. From there on everything is generated from the geometry, with fixed-seed hashed
noise:

1. **One height field** in world units per sheet: grooves from the line mask, `Model.groove()` (negative depth = weld
   bead), `bolts()`, `radial()` turned relief. The normal map, the cavity mask (lower than the surroundings) and the
   raised mask (higher) all come from it, so the layers agree.
2. **Masks from the geometry**: bevel / edge (bevel faces + raised details), upward / upright faces, height above
   ground, voxel ambient occlusion (0.25 unit grid of the new model + ground plane, 24 fixed rays, every wheel its
   own).
3. **Albedo**: tone -> broad variation -> a little extra separation of decks and flanks -> rain streaks on upright
   faces -> dirt in cavities, dark gaps -> occlusion -> dust on upward faces, in cavities and near the ground ->
   lighter bevels -> chips at edges down to primer and bare steel -> soot at `Model.soot()` points. No outlines and
   no painted lighting are added.
4. **Roughness / metal**: satin paint (0.46 / 0.06) with broad variation, streaks and rubbed bevels glossier, dust
   and soot matte, bare steel in chips smooth and metallic, rubber matte. Faces that are geometry now use a paint from
   `PAINTS`: `rect` = robust colour of a region of the original sheet (tyre rubber, wheel discs, fittings), `tone:
   hull` = the common armour tone (gun barrel), or the flattened tone of the part (`plate`, `team`).
5. **Damaged state**: generated as well. The only input is where the damaged original sheet is darker than the
   intact one (blurred): there the surface gets smoke staining, charred matte paint and, at the rim of the burns,
   bare scorched steel; wheels and the damaged track sheet are sooted by the same mask. `"dent": (amplitude, from
   height)` moves the vertices of the damaged model by a smooth repeatable noise vector.
6. **Outputs** (DXT1, full mips), named so that the engine finds them:
   `<sheet>.dds` (albedo; the W3D refers to `<sheet>.tga`), `<sheet>_nrm.dds` (ModernNormalMaps sidecar: R = +u,
   G = +v down, B = out) and `<sheet>_rma.dds` (ModernPBRMaps sidecar: roughness, metal, AO), looked up by
   `MeshLit_Find_Sidecar` in `dx8renderer.cpp` from the albedo name. Both sidecars were checked to be live on this
   model with exaggerated maps (`GX_BAKE_DEBUG="normal rma"`: ripples and a rough / metal checker show in game and
   disappear with `ModernNormalMaps` / `ModernPBRMaps` off). The sheet name must keep the `av` / `nv` / `uv` prefix
   (the engine's vehicle material class). `<sheet>_d*` is the damaged set, `<sheet>_t*` / `<sheet>_t_d*` the tiling
   track sheets (256 x 128 px, 4 links per tile, generated; only the tint of the steel comes from the player's
   track texture). `Model.track()` keeps u along the run at the original density, so `W3DTankDraw` scrolls it as
   before; the links are texture and normal map, not geometry, because static link geometry would not move with the
   scrolling texture.
7. **Team colour**: the `HOUSECOLOR*` sub-objects keep their names, bones, extent, shader and vertex material (the
   engine recolours the vertex material); their texture is now the atlas, where they are a clean light grey (75th
   percentile of the original team-colour texture) with bevels, panel lines, bolts and light occlusion.

What is generic and what is per model: `texbake.py`, `atlas.py`, `dds.py`, `bake.py` and the kit are generic. A unit
description holds the shapes, the paint names of faces that became geometry, and four small tables measured by eye
from the original sheet: `PAINTS` regions, `DECALS`, `GRILLES` and the hashes of the originals.

### Far level of detail

`FAR_SIZE` in the unit description makes `bake.py` build the description a second time with `lod=1` (no bevels,
half the lathe segments, no parts marked `detail=True`, no hidden wheel walls) and `atlas.map_like()` gives those
faces the coordinates of the same charts, so both levels share one sheet. `Model.export(far=...)` writes an HLOD
with two LOD arrays (lowest first, mesh names + `_L`) and puts the muzzle flash card into the aggregate list, which
is drawn at every level and is still the first sub-object on its bone for `W3DModelDraw`.

Engine side: retail never selects a LOD (`Prepare_LOD` is commented out in `RTS3DScene::Visibility_Check`, and none
of the 8985 retail W3D files has more than one LOD array). `HLodClass::Select_LOD_By_Screen_Size` (new, `hlod.cpp`)
is called there for visible HLODs in the main perspective view: the level is the first one whose `MaxScreenSize`
(share of the screen area covered by the bounding sphere) is not exceeded, with 15 % hysteresis. `FAR_SIZE = 0.02`
switches at a tank length of roughly 150 px on a 1728 px wide view: normal gameplay zoom shows the far level.

### Measured on the Crusader (Apple M-series laptop, 27/12/2026)

| | |
|---|---|
| Triangles | 6331 near (wheels with real hub, dish, rim and tyre), 1083 far (original 235) |
| Atlas | 2048 px albedo at 33.6 texels per world unit (the upscaled original sheet has about 36), 259 charts, 79 % used; normal and RMA maps 1024 px |
| Pack | 9.5 MB: per state 2.7 + 0.7 + 0.7 MB of sheets, two track sheets, two W3D |
| Bake, both states | about 80 s at 2048 px on an idle machine (up to 170 s with other work running), about 30 s at `--size 1024` |
| Determinism | two full runs: the same SHA-256 for all 14 files and the .big, with the upscaled source (`dea17bdf...13bf`) and with `--no-hd` (`4d02dad2...1efa`) |
| 60 Crusaders on screen at gameplay zoom, uncapped | median frame time: original 14.6 ms, rebuilt 14.9 ms: about +2 % (4 x 600 frames each; the machine was shared with another job, single runs vary by 0.3 ms). Without a far level the 4153-triangle model of the first round cost +11 % |

Determinism was checked on one machine only: the code uses plain numpy element-wise maths, but a few matrix products
go through BLAS, so byte equality across machines / numpy builds is not proven (a C++ port should fix the summation
order).

### What may be shipped

| Shippable (our own work) | Generated on the player's machine only (contain or derive from the player's files) |
|---|---|
| every `.py` in this folder, `units/<model>.py` (shapes, names, hashes of the originals, regions of the original sheet to read base colours from) | everything `bake.py` writes: `Art/W3D/*.w3d` (measured pivots / materials), `Art/Textures/*.dds` (transferred paint), the packed `.big` |
| this README | the measured reference (`measure.py` output; `bake.py` keeps it in memory, `units/*.ref.json` of the two first-pilot units are legacy and must be regenerated on device before a release) |

`build_models.py` (first pilot, original-sheet mapping) skips units with `BAKE = True`. Never add a baked texture,
a built W3D of a baked unit or a pack to git.

## Not supported yet

The measured dents of the damaged original (the damaged model gets computed dents instead), more than two levels
of detail, skinned meshes (vertex influences are read but not written), animations (`W3D_CHUNK_ANIMATION*`),
emitters / proxies, collision boxes, multi-pass or multi-texture materials, alpha-tested parts,
vertex colours, `ZHC` palette-recoloured sheets (nothing special is needed for them, but it is untested) and the
wreck / debris models (`*_D1` ... stay original).
