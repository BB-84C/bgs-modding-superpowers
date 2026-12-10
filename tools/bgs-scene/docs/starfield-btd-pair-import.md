# Explicit Starfield BTDB diagnostic pair import

`godot/starfield_btd_pair_import.gd` accepts two successful stdout packets from the [BTDB CPU reader](starfield-btd-inspect.md), west then immediate east on the same row. The caller explicitly supplies the common logical BTD key, the SHA-256 of the frozen original, and the expected west file-convention cell XY. The importer does no file I/O. It checks both strict JSON envelopes, producer schema and Starfield edition, cell XY and source identity, location metadata, ordered 128×128 integer counts/ranges and SHA-256 of each raw little-endian u16 plane. It cannot hash the unopened BTD or compressed stream itself; their identity is caller-pinned/producer-reported. Both packets must pass, agree on source and global header, and have consecutive compressed ranges before any mesh is constructed. Failure returns `ok:false`, `mesh:null`, and an error, with no partial geometry or raw array.

```gdscript
const Pair = preload("res://starfield_btd_pair_import.gd")
var pair := Pair.import_east_pair(west_stdout, east_stdout, expected_btd_key,
        expected_btd_sha256, Vector2i(0, 0))
if pair.ok:
    var sample_mesh: ArrayMesh = pair.mesh
```

The result is a materialless diagnostic mesh with 256×128 original samples, 32,385 quads, and 64,770 triangles. For quad corner `i` in row-major order, indices are `(i,i+256,i+1)` and `(i+1,i+256,i+257)`. Local diagnostic vertices are `(column, u16/65535, -row)`; a mesh triangle linearly interpolates between those samples on the documented diagonal. The seam between columns 127 and 128 contains 127 quads spanning adjacent distinct samples. No sample is averaged, duplicated or extrapolated; no skirts, materials, UVs, collision, scene placement, engine-world Z, native tile spacing or runtime overlay are inferred. Stored BTD intervals are metadata only. The default worker is unchanged. The [headless contract test](../tests/godot/test_starfield_btd_pair_import.gd) consumes the two original CLI packets and an independent frozen 640×640 raw lattice.
