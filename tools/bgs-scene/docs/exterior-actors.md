# Actors in classic native exteriors

The finite worldspace view and the classic streaming builder now expand `ACHR` rows returned by xEdit `cell.references`. The source is the current plugin graph in xEdit, not a running game or a save. No actor is moved from its authored cell to simulate an AI package.

* The renderer keeps one actor origin, rotation and scale across the entire outfit. Head and hands are not independent ground contacts. The `actor-<full ACHR id>-<part>` identifiers match the interior package convention; ordinary REFRs retain their previous transform and cache route.
* A second, separately pinned native package carries the actor parts. The stock resolver recognizes embedded texture aliases, and an MO2 stream resolves through its own profile with **no** stock fallback. Optional failures are attached to the actor/part. The static scene remains usable if an actor's mesh or dependency is missing. The streamed package is owned by the same cell root as its surroundings. Moving the window drops that root; returning to a cached cell remounts its packages.
* FO4 uses the same race skeleton, face detail and hair-color inputs as interiors. The exterior shader reads the lookup's authored color row without mip interpolation and preserves coverage from the original hair card. It does not reproduce the full indoor light rig.
* Skyrim guards can inherit `Traits` via `TPLT` and a leveled NPC list (`LVLN`). The preview keeps the original actor and base NPC IDs and identifies the concrete appearance donor as `preview_traits`. A leveled outfit (`OTFT → LVLI`) with `Use All` supplies all entries, including nested armor lists; for a choice, the first declared candidate is used. This is deliberately deterministic, not a level/quest/random roll. Cycles and incomplete lists do not abort a whole cell.
* Initially disabled or deleted actors are omitted. A direct enable parent (`XESP`) is checked against its winning record's initial flags, respecting the opposite-state flag. This does not evaluate scripts, recursive game state, packages, combat or AI. The preview covers the requested grid's records, not an exhaustive search of a separate world-wide persistent group. The current pose is the bind pose; see [idle feasibility](idle-pose-research.md).

## Useful test locations

| World and grid | Expected record-driven content |
|---|---|
| Skyrim SE `0000003C`, `[4,-12,4,-12]` | Riverwood's enabled guard group. `AlvorREF` (`00013482`) and `GerdurREF` (`00013489`) are actually in their houses, `000133C8` and `000133C7`; their schedules do not move them outside in this viewer. |
| Fallout 4 `00000F94`, `[0,1,0,1]` | Diamond City market residents. The local `LAND` lacks a height field: the object meshes provide the floors. The named `DiamondCityExt` cell in the Commonwealth is **outside** the gate. This child world inherits LOD data via `WNAM`/`PNAM`, not placed objects or actors. |

A finite receipt's `roster.actors` lists the requested parts, their actual `exported` state, and degradation reasons. `package.instances` is the admitted total, while `roster.instances` is the static placement count before export. A stream frame reports `actor_parts_by_cell` alongside `resident_keys` in the worker receipt. An empty list for a resident cell is different from a missing key after eviction. To compare the scene with and without actors, render the **same** pinned object, terrain, water and ring inputs with identical poses; omit only the actor package pins from the baseline. Disable neither depth nor occlusion.
