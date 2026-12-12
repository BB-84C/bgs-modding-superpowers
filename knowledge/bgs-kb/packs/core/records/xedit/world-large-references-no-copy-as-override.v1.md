---
id: xedit.world-large-references-no-copy-as-override.v1
title: Large References (RNAM) can never be carried by a plugin override
kind: gotcha
domains: [xedit, plugin-format]
appliesTo:
  games: [SkyrimSE, SkyrimAE, SkyrimVR, Fallout4, Fallout4VR, Starfield]
  engineFamilies: [creation-engine, creation-engine-2]
canonical:
  answer: >-
    The WRLD "Large References" member (RNAM) is declared with dfNoCopyAsOverride in
    xEdit's shared TES5/FO4/FO76/SF1 definitions, mirroring Creation Kit behaviour.
    records.copy_into override and elements.add_child both refuse it, so any plugin
    that overrides a worldspace silently drops the winning record's large-reference
    list; keep the worldspace un-overridden (interior cells or record-level patches)
    when that payload must stay intact.
  confidence: verified-tooling
queryKeys:
  - Large References
  - RNAM
  - dfNoCopyAsOverride
  - copy as override
  - WRLD override
  - large refs dropped
severity: high
sources:
  - kind: tooling-docs
    ref: TES5Edit-contrib Core/wbDefinitionsCommon.pas
    sectionPath: wbWorldLargeRefs definition (lines 7840-7863; .IncludeFlag(dfNoCopyAsOverride))
  - kind: project-internal-doc
    ref: <WORKSPACE>\.dsh\artifacts\bgs-classic-crate-writer\REPORT.md
    sectionPath: 结论 5（RNAM 两条独立拒绝实测）
lastReviewed: "2026-12-09"
schemaVersion: 1
---

# Large References (RNAM) can never be carried by a plugin override

`wbWorldLargeRefs` (used by the TES5, FO4, FO76 and Starfield record definitions) carries
`.IncludeFlag(dfNoCopyAsOverride)` with the upstream comment "CK does not copy this on overrides".
The flag is applied at the schema level, so no automation path gets around it:

- `records.copy_into` with `mode: override` cannot bring the member along; the copy source is the
  record you name, and the member is filtered out of the override payload.
- `records.copy_into` with `deepCopy: true` on a record that owns a ChildGroup copies the child
  group contents instead of the record payload, so the WRLD body (including RNAM) stays default.
- `elements.copy_child_to` targeting the RNAM member index is rejected with
  `mutation_not_allowed` ("target cannot accept the addressed source child at the requested index").
- `elements.add_child` on the same index is rejected with "target cannot accept a child at the
  requested index".

Consequence for scene work: an exterior REFR override forces xEdit to create the parent WRLD
record in the plugin, and that WRLD override necessarily lacks RNAM. Any worldspace override is
therefore a large-reference regression relative to the DLC master that wins today. Interior cells
need only a CELL override, and a CELL payload copies faithfully, so indoor edits keep parent parity
at 100% with no WRLD override at all.

Measured on 2026-12-09 with the forked daemon contract 0.26 (Skyrim SE 1.5.97, HearthFires/Dragonborn
winners): CELL `000099A2` copied 12/12 members identical, REFR `00031457` copied 4/4 identical, while
WRLD `0000003C` matched 16/17 members and only `Large References` could not be reproduced. Interior
CELL `000133C6` copied 13/13 identical with zero WRLD records in the plugin.
