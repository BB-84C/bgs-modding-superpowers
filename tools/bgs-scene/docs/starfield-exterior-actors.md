# Starfield exterior actors

Finite WRLD exports and the resident BTD window separate active `ACHR` records from static instances in the same paged `cell.references` response. Use 100-metre cells, floor coordinates for negative grids, deduplicate by full FormID, and reject deleted or initially disabled rows. Use the ordinary Starfield actor graph, race skeleton NIF and relaxed idle endpoint. Character/face morphs, behavior playback and cloth simulation are not part of this approximation.

Export the parts after the static packages. Static cache entries never stand in for actor geometry. A split part receives only its model bindings and the poses for the rigs it actually uses. A streamed package belongs to its cell generation, is admitted as hidden until the cell is ready, and is released after hash acknowledgement; a stale generation cannot become visible. `actor_cells` in the resident frame describes actors with admitted parts in the visible near window. Empty windows keep rendering terrain and objects. The pre-existing actor transform path keeps the authored placement for every part instead of independently snapping hands, faces and boots to terrain.

The BTD camera uses a 0.08 m near plane. The previous 5.0 setting is appropriate in LAND units but clipped the entire person at conversational distances in Starfield. LAND is unchanged.

Acceptance: New Atlantis `0001251B`, `[1,3]` by the medical station, 3 people and 31 parts. Compare a finite job with and without its actor package, then cross to `[1,2]` and return with a 1-cell resident window. Compare the first frame with the return frame separately: the resident window and the finite loader do not necessarily include the same RNAM geometry.
