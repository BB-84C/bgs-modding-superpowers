# Exterior lighting: one sun, three games, three layers

Shared contract for `exterior_view.gd` (objects + Starfield BTD terrain) and `lod_ring_layer.gd`
(LAND near ground and the LOD ring). Written 2026-12-10 after the three-game acceptance
(Starfield Eleos, FO4 (7,7), TES5 Riverwood); keep the numbers in one place so the three games
cannot drift into different lighting.

## Who owns which layer

| layer | drawn by | lit by |
|---|---|---|
| placed objects (all games) | `exterior_view.gd` `OBJECT_SHADER` | the `DirectionalLight3D` (real shadow map) |
| Starfield near terrain (`terrain.source: btd_surface`) | `exterior_view.gd` `BTD_TERRAIN_SHADER` | the same `DirectionalLight3D` |
| LAND near ground + LOD ring (`terrain.land_layers`) | `lod_ring_layer.gd` (fo4-world) | **self-lit** from the shared tuple below |

`exterior_view.gd` creates exactly one `DirectionalLight3D` and one `WorldEnvironment`; no job may
add a second light rig. The ring/near shaders are `unshaded` and compute their own lambert term
from `LodRingLayer.set_scene_light(...)`, so they must NOT also be lit by the directional light.

## The hand-off (agreed with fo4-world, 2026-12-10)

```
LodRingLayer.set_scene_light(dir_to_sun, sun_linear, ambient_linear)
```

- `dir_to_sun` — world space, y-up, unit vector pointing **at** the sun. `DirectionalLight3D`'s
  `transform.basis.z` is exactly this; `exterior_view.gd` passes it directly.
- `sun_linear` — `light_color * light_energy`, linear RGB. Above ~1.5 the ring over-exposes
  (it multiplies albedo directly), so the sun block stays at or below that.
- `ambient_linear` — sky ambient colour x ambient energy, linear RGB.

Called once from `_build_environment`. The setter is looked up dynamically
(`Callable(LodRingLayer, "set_scene_light").is_valid()`), so `exterior_view.gd` still loads against
a tree that has not merged the ring layer's light support. The parameters are typed `Vector3`; do
not pass `Color`.

## The `sun` block (optional, per job)

```json
"sun": {"angles": [-38, -128, 0], "energy": 1.8, "color": [1.0, 0.96, 0.88],
        "shadows": true, "shadow_distance": 15000}
```

Defaults: fixed afternoon `angles [-38, -128, 0]` (degrees, Godot Euler), `energy` 1.8,
`color` warm white, `shadows` on. A job overrides any subset; the same tuple drives both the light
node and the ring hand-off.

### Shadow distance must follow the terrain unit (measured, 2026-12-10)

TES5/FO4 world units are ~1.4 cm; Starfield's are metres. One default cannot serve both:

| `terrain.source` | default `shadow_distance` | why |
|---|---|---|
| `land_layers` (TES5/FO4) | **15000** (≈210 m) | 420 would be a 6 m shadow box — nothing casts |
| `btd_surface` (Starfield) | **420** | 420 m; 15000 would be 15 km, every texel a building |

With the old single default of 420 the shadow-on and shadow-off renders of the same FO4 pose were
**byte-identical**: the scene looked shaded (ambient only) but nothing was projected. Verification
that actually discriminates: render the same job twice with `sun.shadows` true/false and diff the
PNGs — identical bytes means no shadow is being drawn; the accepted FO4 pose differs on 1.03 % of
pixels (max delta 173) at a 14° test sun.

Known limit: the ring/near terrain is self-lit, so it receives no cast shadow. Objects shadow each
other (and any lit geometry). Terrain shadows are fo4-world's file to enable.

## Environment (WorldEnvironment)

| setting | value | note |
|---|---|---|
| background | `ProceduralSkyMaterial` (blue top / pale horizon) | |
| ambient source | `AMBIENT_SOURCE_SKY` | |
| `ambient_light_sky_contribution` | 0.6 | pure sky ambient paints every shadowed face blue |
| `ambient_light_color` | 0.68, 0.71, 0.76 | neutral daylight grey blended into the sky tint |
| `ambient_light_energy` | 0.55 | |
| tonemap | `TONE_MAPPER_ACES`, exposure 1.0 | no per-scene exposure tweaks |
| fog | exponential, density 1.2e-7, sky unaffected | |

`ambient_color`, `ambient_energy`, `ambient_sky_contribution` and `fog_density` are optional job
fields; the values above are the defaults and the ones the acceptance images used.

## Object shading (`OBJECT_SHADER`)

- Light comes from the **geometric face normal** (`cross(dFdx, dFdy)` of the world position),
  oriented toward the camera, then transformed to view space. Package-authoring shading frames are
  not trustworthy: the Starfield exporter ships a flat geometric normal, so lighting a surface by
  `NORMAL` alone leaves it lit only by ambient (dark and blue).
- A package normal page, when bound, only perturbs that normal (`NORMAL_MAP`,
  `NORMAL_MAP_DEPTH = 1`).
- `ROUGHNESS = 1`, `SPECULAR = 0`: a pure lambert preview, so "flat white" in a review means the
  material has no authored albedo, not that lighting failed.
- Albedo = colour page x `tint`, where `tint` is the package's constant colour. Surfaces with no
  colour page in any archive and no admitted Layer0 tint get a **stand-in** colour: the colour word
  in their own material file (`...TileGrey01` -> grey) when it has one, otherwise a dark neutral
  metal (`0.24`), recorded as `color_source: material_name_constant` in the scene's `meshes.json`.
  Nothing falls back to the viewer's invented white any more; a job can still set
  `debug_untextured: true` to paint every surface that binds no colour page magenta, which is how
  "how much of this picture has no colour page" was measured (Eleos: 57 of 2,837 surfaces,
  9.5 % of draws but only 2.4 % of triangles -- the white structure is a textured light metal).

## Alpha cut-out

`alpha_cut` is a package raster flag. Coverage comes from:

- the package's separate opacity page when one is bound (`has_opacity`), which is how Starfield
  stores leaf/foliage cut-out (`*_opacity.dds`, usually BC4U); or
- the **colour page's own alpha channel** when no opacity page exists — TES5 has no separate page,
  its `NiAlphaProperty` test rides in the colour page alpha. Sampling a neutral page instead made
  every pine render as solid jagged triangles.

Cut-out is a `discard`, not a blend: blend order on foliage cards is wrong without sorting.

## Starfield BTD terrain (`BTD_TERRAIN_SHADER`)

- `index_tex` (640x640 RGBA8, `filter_nearest`): R = base material index, G = secondary material
  index, B = blend weight (mirrored into a separate R8 `weight_tex` sampled `filter_linear`).
- The weight page **is** effective (203 distinct values; 12.9 % of the 409,600 samples are partial
  blends). What produces the blocky material boundaries is the *index* being per-sample: the layer
  pair is constant across each 0.78 m sample, so nearest sampling paints a staircase wherever the
  secondary layer changes. The shader therefore reads the **four neighbouring samples** and blends
  their layer colours bilinearly — a boundary becomes one-sample (0.78 m) ramp instead of a block
  edge. Measured on Eleos: base index is uniform (LDefault006Base, all 409,600 samples) and 5,678
  sample-boundary transitions carry visible weight, i.e. the staircase was the secondary index.
- Lighting: same sun node as the objects; `NORMAL` built from the geometric face and flipped to the
  camera.
