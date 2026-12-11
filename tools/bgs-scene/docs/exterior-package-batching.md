# Exterior object package batching

An exterior job still renders one world, terrain, light rig and camera. The object input in `bgs-scene-exterior-view/v1` can be a single `package` pin, or an ordered, nonempty `packages` array of pins. Each pin contains an absolute `scene.json` path, byte length and SHA-256. The forms are mutually exclusive; omitting both is a terrain-only job. The individual package format is unchanged.

## Starfield worldspace builder

The live roster is collected over the requested inclusive cell grid. Persistent placements repeated by grid queries are collapsed by full eight-digit REFR FormID before building model groups. Each eligible placement is then assigned exactly once. Shapes generated from one placement are never divided between packages, even if their geometry crosses a cell boundary.

- With at most 4,096 placements, use the single-package path without reordering the input.
- For a larger roster, bucket placements by their translation in the native horizontal plane: `(floor(x / 100), floor(y / 100))`. Use the order south-to-north, then west-to-east, and sort each bucket by full REFR ID. Pack consecutive buckets into each package up to 4,096 placements. A bucket above the limit is split by the same REFR order, not by clipping geometry. A negative coordinate uses floor, not truncation.
- All parts use one frozen asset root and the same material database. A model used by placements on both sides may appear in more than one export, but no placement is copied. The native per-package model, placement, draw and byte limits are unchanged. `build.json` records each successful part's requested placements, models, export counts, skip count, examples, and elapsed time. No output job is published if any part fails.

## Renderer and receipts

The worker validates each package pin and loads the packages into the same Godot world after terrain assembly. File IDs, surfaces, textures and material caches remain package-local, including when two manifests use the same ID for different assets. A placement's grounding is computed against the same full terrain using all its surfaces in its own package. A draw instance ID appearing in distinct packages is rejected; repeated draw IDs within a single package represent multiple surfaces and are valid.

`objects.instances` remains the count of drawn surfaces, not the number of REFRs. `objects.unique_placements` and `objects.package_count` describe instanced records and loaded packages; `objects.parts` gives the per-package counters. Asset counts sum package-local resources, so repeated textures in distinct packages count twice. In an exported worldspace receipt use `roster.instances` for requested placements and `objects.unique_placements` for placements represented by rendered-package draw rows. Check package skips before interpreting the difference. With `keepPackage`, each Starfield part's complete native skip ledger is beside the package as `<part>-skipped.json`; the inline receipt carries the count and a few examples only.

For BTD ground contact, the renderer only corrects a placement when its lowest world-space mesh vertex is within 0.75 m of a valid terrain sample (approximately one Eleos LOD0 sample spacing). The signed correction is `terrain_z - lowest_z`, added to its existing world Z. Larger separations (chains, raised floors and embedded geometry) and footprints outside the sampled grid retain authored Z. FO4 uses the same signed rule with its existing 72 BU tolerance.
