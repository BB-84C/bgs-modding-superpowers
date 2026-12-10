# Explicit Starfield BTDB height + surface diagnostic import

`godot/starfield_btd_surface_import.gd` consumes two arrays of existing [native cell packets](starfield-btd-inspect.md). Each array covers the same bounded rectangle of up to 5×5 cells, in +X then +Y order from `southwest_xy`. No shader, file or texture is loaded. The default worker and the existing [height-only interfaces](starfield-btd-mosaic-import.md) are unchanged.

```gdscript
const Surface = preload("res://starfield_btd_surface_import.gd")
var region := Surface.import_surface_region(height_packets, surface_packets,
        expected_key, expected_btd_sha256, Vector2i(-2,-2), Vector2i(5,5))
```

Every height packet passes the same admission used by `import_region`. A surface packet must match the admitted source key, physical path, byte count and expected source SHA; the ordered cell identity; and the compressed frame location, lengths, index and SHA. The consumer then validates the 16,384 unsigned words, four original 8-byte rows and their exact source quadrant positions/offsets, and the original unsigned 32-bit LTEX list against their respective hashes. Every packet's LTEX list must agree. This is declared source identity corroborated across the two native packets, not a rehash of an unopened BTD or compressed stream. Wrong cell order, inferred quadrant positions, or an incomplete pair are not accepted. The module allocates no mesh until every pair is admitted. A failure returns `ok:false`, `mesh:null`, and an error, not a partial array or mesh.

The result keeps the height-only region's materialless diagnostic `ArrayMesh` and metadata, plus:

- `surface_codes_u16le`: lossless bytes in sample row-major order, with the same `sample_shape` as the geometry. For local sample `(x,y)`, call `decode_u16(2 * (y * sample_shape.x + x))`. This is data, not a color or a texture.
- `quadrants`: original eight bytes per row (a `PackedByteArray`), file/cell quadrant coordinates and source offset, ordered row-major within the selected rectangle. Use `quadrant_shape` as its dimensions. Each row corresponds to a 64×64 block of original sample words; no interpretation of row bytes is implied.
- `ltex_form_ids`, `ltex_u32le_sha256`, `surface_u16le_sha256`, `cell_surface_sha256` and `cell_frames`: ordered raw IDs and byte identities/provenance. Cell entries are ordered in the request's +X/+Y grid order.

An opaque source word may use any of its 16 bits. Nothing treats those bits or the quadrant rows as blend weights, chooses a shader slot, resolves a material, or assigns engine-world Z. The mesh uses the documented height-only diagnostic coordinates and does not add samples or surfaces.
