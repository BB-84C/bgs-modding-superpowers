# Starfield: static interior actors

The worker expands enabled, non-deleted `ACHR` entries in a live interior CELL. `roster` and `view` use the same resolver. Each part has an `actor-<ACHR>-<ordinal>` instance ID; the normal REFR path, other games and exterior rosters stay separate. In a view receipt, inspect `cell.actors[].parts[].exported` for actual admission and `degradations` for approximation notes.

## Which records supply a draw?

- Resolve winning records at every hop. `NPC_.ACBS.Flags` selects sex, `RNAM` selects the race, and the scale is `ACHR.XSCL × NPC_.NAM4` (or `NAM6` when no upper bound exists) `× RACE.DAT2` sex-specific height. Placement angles arrive in degrees. Convert once, reversing the clockwise heading for the package matrix.
- Clothing follows `NPC_.DOFT → OTFT.INAM → ARMO.Models[].MODL → ARMA`. Choose the matching primary or additional race and the third-person **Biped Model** (`Male Biped Model.MOD2` or `Female Biped Model.MOD3`), never the dropped item or first-person model. Several clothing addons can share a `BO64` slot. Keep all of them, then fill uncovered skin slots from `NPC_.WNAM` or `RACE.WNAM` via the same ARMO and ARMA graph.
- `RACE.Head Parts and Bone Modifiers → <sex> Data → Head Parts[].HEAD → HDPT.Model.MODL` supplies default face components; NPC head parts can provide hair, brows and facial hair. These are neutral meshes. The stock FaceMeshes archive also contains individual `facegendata/facegeom/<plugin>/<local-id>.nif` heads with a `BSFaceGenNiNode` root, not a standalone head NIF for every NPC. This preview does not substitute them or apply NPC facial phenotypes (`starfield_face_morph_unapplied`). `ARMA.NAM4/NAM6` links to a world `MRPH`; `TCMP` points to a chargen morph directory. The preview reports `starfield_body_morph_unapplied` instead of applying those deltas.

## Native binding

A model row in a Starfield `--place-matrix-file` may be followed by `rig <model-id> <logical skeleton NIF>`. The path is from `RACE.Skeleton Data → <sex> Data → ANAM`; the `.rig` in `NAM5` is not used for animation. The dependency scanner and the package input budget include the explicit NIF. Rigs are keyed by logical part model, and conflicting skeletons do not silently overwrite each other.

In a skinned `BSGeometry`, the external `.mesh` contains the positions and per-vertex `(uint16 bone index, uint16 weight)` pairs. For all-null bone refs in `BSSkin::Instance`, use the attached `SkinAttach` (`SkinBMP`) names in `BSSkin::BoneData` order. Each 68-byte bone row contains a 16-byte bound and a 52-byte skin-to-bone transform. Resolve each name against the skeleton's NiNode hierarchy. The palette fed to the existing CPU skinning step is `inverse(shape-world) × bone-world × skin-to-bone`. The ordinary draw transform then applies shape-world once. This matters for parts such as hands whose own serialized shape transform can be identity. Missing, malformed, ambiguous or incomplete bone maps never produce a partial palette. The exporter records `starfield_race_bind_pose`, `starfield_race_bind_unresolved`, or `starfield_actor_skeleton_missing` as applicable.

The default head can use an uncompressed DX10 RGBA8 sRGB color page. Keep that page and its sRGB tag; legacy uncompressed BUMPDUDV normals and LUMINANCE roughness are validated but reported as channel fallbacks rather than reinterpreted as compressed blocks.

This is a static preview, not an animation, evaluated quest state, procedural outfit roll, or character-specific likeness. No plugin or game asset is written back.
