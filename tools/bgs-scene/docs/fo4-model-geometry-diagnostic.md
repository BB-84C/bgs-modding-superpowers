# FO4 model geometry diagnostic (BS130)

`bgs-scene-terrain inspect-fo4-model-geometry --game fallout4 --root ABSOLUTE_FROZEN_DATA --input meshes/.../MODEL.nif --block INDEX`

This opt-in CPU command reads a bounded BS130 NIF (1 MiB). It does not read plugins or load DDS/BGSM, and cannot render. `bgs-scene inspect` is unchanged; it never falls back to this diagnostic. The footer root determines which of the following two profiles is eligible.

## `BSLeafAnimNode` root (existing LOD profile)

The existing profile is unchanged (64 blocks and bounded direct children). Only a linked `BSMeshLODTriShape` with a `BSLightingShaderProperty` may be selected. A sibling `BSTriShape` with `BSEffectShaderProperty` is classified separately; it is not selected or silently removed. Both children are checked for malformed references and bad geometry. Unqualified AV types, shader pairings, and unexpected tails are refusals, not partial success.

A successful `bgs-scene-fo4-model-geometry/v1` envelope binds the physical frozen NIF SHA. Its `root.children` and `parts[].block_index` are real NIF block indices. The one selected `parts[]` member owns:

- `positions`, `uvs`, `indices`: shape-local XYZ/UV and the original flat uint16 index order, widened for JSON. No UV flip or axis change is applied.
- `source_world_matrix_row_major`: composed NIF-model transform (`root * shape`), applied once. It is not an instance/REFR matrix.
- `lod_triangle_counts`: the three original count words, validated against the total triangle count; the consumer must not guess game LOD selection or treat every band as runtime draw calls.
- `color_lanes_u8x4`: four raw bytes per vertex when present (empty otherwise), no tint, wind, or alpha interpretation.
- `alpha`: raw `NiAlphaProperty` classification, and `material`: authored lighting shader BGSM declaration. Neither is evaluated and no sidecar is opened.

For the original `FoothillsShrubMedium01.nif`, select block 2 (1,136 vertices, 928 triangles, original counts `[512,416,0]`); block 6 is an effect sibling. This packet is sufficient for a CPU-only diagnostic mesh adapter using only the selected arrays and model matrix. Existing BTR/BTO importers do not accept this schema. No standard-material suitability, choice of LOD range, transparency, runtime visibility, collision, or game-space placement is implied.

## Ordinary `NiNode` root (`profile: static-ninode-geometry`)

This profile permits at most 96 blocks, 16 child links per node and 16 edges from the root. The explicit block must resolve to one reachable, non-hidden, uncontrolled and unskinned `BSTriShape` through ordinary, non-hidden, uncontrolled `NiNode` ancestors. To detect duplicate parents and cycles, the diagnostic follows child lists in `BSOrderedNode` and `NiBillboardNode`, but neither is allowed on the selected path. Unrecognized branch types, null/out-of-range child references, repeated children, and malformed selected attributes/indices fail closed. Unselected triangle payloads, effect shaders and derived node behavior are **not** decoded or validated as renderable.

The output has one entry in `parts`, ordered `ancestors`, a `nodes` structural table, and IDs in `excluded_shape_blocks`. The selected part contains shape-local XYZ, UV, indices in original order, and the composed NIF matrix (root through selected shape) separately. End-to-end geometry sizes and indices are checked against the selected block extent. The shader must be an uncontrolled `BSLightingShaderProperty`; its prefix, subtype and texture-set locator are reported without material evaluation, and `material` is null. An optional uncontrolled `NiAlphaProperty` is reported as raw metadata only. Neither authored shader tails nor texture sets are evaluated. No special block number or file name determines eligibility.

On the original `LightOilLampOn.nif`, block 68 produces 1,088 vertices and 1,368 triangles along `0 → 3 → 68`; its shader name is empty and the texture set is embedded. Eight animated effect shapes are excluded, including the same-parent block 72. This is the static lamp body source geometry only, not a working lamp material, Alpha test, animation, light source or whole-NIF import.
