# Skyrim SE FaceGeom bind space

BS100 `BSDynamicTriShape` positions under `BSFaceGenNiNodeSkinned` do not all use the same origin. Eyes and mouths can be head-local while a high-poly replacement head, its hair and its beard are already in actor space. A zero translation on the shape does not decide which case applies.

For the existing head-attachment path, find the reachable `NPC Head [Head]` entry in that shape's own skin-instance bone list. Read the corresponding `NiSkinData` row in that order, skipping each preceding row's variable-length weights. Compose the head node's world transform with this skin-to-head bind and the original shape-local basis. The shape's authored non-zero translations still follow the original node graph. An unreadable or singular optional bind keeps the previous head attachment and records `facegen_head_bind_unavailable`. No model name, vertex height or plugin ID selects the correction.

This is still a head-bound static preview, not full animation or a replacement for the NPC's face tint. The existing idle-pose projection follows the corrected bind. The classic asset regression checks local, fully cancelled and partially offset transforms, including a second bone behind a variable-weight record.
