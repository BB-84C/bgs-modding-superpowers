# Fallout 4 exterior palettes and blended stains

A pink-looking BC1 page can be a set of lookup indices, not an albedo. The
native reader checks the BGSM v2 `bGrayscaleToPaletteColor` flag **and** slot 3.
The diffuse stays in its original color binding; the optional `fo4_palette`
member on `single-layer-v1` refers to another packaged color texture. `row`
is the clamped `fGrayscaleToPaletteScale` V coordinate, including zero. `bgra`
marks a B8G8R8A8 table whose source bytes were retained unchanged. The exterior
shader samples the diffuse red component *without* an sRGB conversion for the
lookup coordinate, samples the palette as color, and keeps source coverage.
Materials using different rows do not share a shader material. A missing or
unsupported lookup leaves the original base page drawable and records the
fallback. Package consumers that don't implement the lookup can display the
base index page instead. This is not an exact simulation of per-instance
material swaps or the game's exposure.

A second case is the FO4 v2 BGEM decal with a base texture, source-alpha /
inverse-source-alpha factors (6/7), depth test on and depth write off. Its
opacity multiplier may be one even when its *texture* provides varying alpha.
For unlit, non-blood decals without alpha test the reader binds the base page
as diffuse and uses the existing source-over variant, not an opaque white
placeholder. `GrayscaleToPaletteAlpha` enables the coverage lookup from the
second effect texture, with a fixed middle row as a preview approximation.
Other effect materials keep their existing emission or lit-effect handling.

Only complete FO4 exterior color mip chains are uploaded with mipmapping;
truncated ones still use their valid top level. The lookup itself samples LOD 0
to avoid blending unrelated rows. The consumer does not modify the source DDS.

The row interpretation agrees with the [FO4 palette atlas audit](https://github.com/matiaszanolli/byroredux/blob/f683f374f1cf815c24fd4a57a0173c9a690544b0/.claude/issues/3927/ISSUE.md).

## Regression checks

Register the native tests with `BGS_SCENE_TEST_WORK_ROOT` pointing to a new
owned work directory distinct from process TEMP. Run `ctest -C Release -R
'bgs_scene_fo4_authored_(palette|glass)_tests' --output-on-failure` and run
`test_exterior_opacity.gd` against the staged Godot project. Compare the
Commonwealth viewport with `objectLod:true`, `grid:[-8,-3,-6,-1]`, eye
`[-21504,1500,11264]`, aim `[16384,1400,24576]`, up `[0,1,0]`, vertical FOV 70.
The right-side buildings include `00108C61` and `00108C02`, with the thin
`0023126C` / `0023126D` stain surfaces in front of the masonry. Preserve the
actual placement while checking the change in material, not just the DLL or
source revision.
