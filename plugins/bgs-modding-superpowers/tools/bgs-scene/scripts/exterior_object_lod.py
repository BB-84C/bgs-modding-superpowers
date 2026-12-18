"""Freeze native object-LOD packets and their authored diffuse atlases for one overview."""
import json
import time
from pathlib import Path

SCHEMA = 'bgs-scene-object-lod-layer/v1'
PACKET_BYTES = 16 * 1024**2
ATLAS_BYTES = 128 * 1024**2
TOTAL_BYTES = 192 * 1024**2
TRIANGLES = 1_800_000
# local_plan visits the fine band first, nearest-first within each band. Reserve
# 100k triangles for the far band, but let it use any remaining frame capacity:
# six generated Riverwood L16 tiles need 236,014 triangles, not the stock 80k.
LOCAL_TOTAL_TRIANGLES = 900_000
LOCAL_TIER_TRIANGLES = {4: 800_000}
LOCAL_TOTAL_BYTES = 128 * 1024**2


def object_key(world, level, x, y):
    return f'meshes/terrain/{world}/objects/{world}.{level}.{x}.{y}.bto'


def atlas_keys(data):
    sources = [*data.get('parts', []), *(data.get('texture_sets') or []), data.get('atlas') or {}]
    return sorted({keys[0] for row in sources if (keys := row.get('texture_keys')) and isinstance(keys[0],str)
                   and keys[0].startswith('textures/') and keys[0].endswith('.dds') and '..' not in keys[0].split('/')})



def local_plan(world_bounds, near, levels=(4, 16), *, moving=False):
    """Select nearby authored object tiles inside the fixed terrain bands."""
    x0,y0,x1,y1 = near
    cx,cy = (x0+x1+1)/2, (y0+y1+1)/2
    output = {}
    for level, rect in zip(levels, world_bounds):
        lo_x,hi_x,lo_y,hi_y = (int(v)//4096 for v in rect)
        coords = [(x,y) for x in range(lo_x//level*level,hi_x,level)
                  for y in range(lo_y//level*level,hi_y,level)
                  if moving or not (x0<=x and y0<=y and x+level-1<=x1 and y+level-1<=y1)]
        output[level] = sorted(coords, key=lambda p:(max(abs(p[0]+level/2-cx),abs(p[1]+level/2-cy)),p))[:(9 if level==4 else 6)]
    return output


def inclusive_bounds(rect):
    x0,x1,y0,y1 = (int(v)//4096 for v in rect)
    return [x0,y0,x1-1,y1-1]

def build(args, out, root, index, plan, map_bounds, *, local=False, materialize=None):
    import bgs_scene_worker as W
    started = time.perf_counter()
    layer = Path(out) / 'object-lod'
    layer.mkdir()
    admitted, skipped, textures = [], [], {}
    missing_textures = set()
    triangles = total_bytes = 0
    if materialize is not None:
        materialize([object_key(args.worldspace_name, level, x, y) for level,coords in plan.items() for x,y in coords])
    for level, coords in plan.items():
        level_triangles = 0
        tier_budget = LOCAL_TIER_TRIANGLES.get(level, TRIANGLES) if local else TRIANGLES
        for x,y in coords:
            logical = object_key(args.worldspace_name,level,x,y)
            available = (root/logical).is_file() if materialize is not None else logical in index.found or (args.data_dir/logical).is_file()
            if not available:
                continue  # Unauthored world texture is empty rather than an inspection failure.
            try:
                if not (root/logical).is_file():
                    if logical in index.found:
                        index.extract(root,logical)
                    else:
                        import shutil
                        (root/logical).parent.mkdir(parents=True,exist_ok=True)
                        shutil.copyfile(args.data_dir/logical,root/logical)
                # Try strict stock admission first. Partial packets may be classic
                # tiled terrain, generator output with per-part atlases, or FO4.
                options = ['inspect-objects', 'inspect-objects-partial']
                failures = []
                for op in options:
                    import subprocess
                    proc = subprocess.run([str(args.terrain),op,'--game',args.game,'--root',str(root),'--input',logical],
                                          capture_output=True,timeout=45)
                    if len(proc.stdout) > PACKET_BYTES:
                        failures.append(dict(code='packet_budget',bytes=len(proc.stdout)))
                        continue
                    reply = json.loads(proc.stdout)
                    if proc.returncode == 0 and reply.get('ok') is True:
                        break
                    failures.append(reply.get('error') or {'exit':proc.returncode})
                else:
                    skipped.append(dict(tile=logical,reason='native_refused',errors=failures))
                    continue
                data = reply['data']
                count = sum(part['triangle_count'] for part in data['parts'])
                if not count or level_triangles+count > tier_budget or triangles+count > (LOCAL_TOTAL_TRIANGLES if local else TRIANGLES) or total_bytes+len(proc.stdout) > (LOCAL_TOTAL_BYTES if local else TOTAL_BYTES):
                    skipped.append(dict(tile=logical,reason='budget_or_no_visible_parts',triangles=count))
                    continue
                keys = atlas_keys(data)
                alpha_keys = keys if args.game != 'fallout4' else [key for key in keys if any(
                    part.get('texture_keys', [None])[0] == key and (part.get('alpha') or {}).get('test_enabled')
                    for part in data['parts'])]
                for key in keys:
                    if key in textures or key in missing_textures:
                        continue
                    try:
                        source = root/key
                        if not source.is_file():
                            if materialize is not None:
                                materialize([key])
                                if not source.is_file():
                                    raise FileNotFoundError(key)
                            else:
                                source=index.extract(root,key)
                        texture = W._png_from_uncompressed_dds(source.read_bytes())
                        if texture is not None:
                            source = layer/f'atlas-{len(textures)}.png'
                            source.write_bytes(texture)
                        # DynDOLOD's 8192-square Tamriel atlas is 85.3 MB with mips; the
                        # authored LOD atlas budget is a texture budget, not a packet one.
                        if source.stat().st_size > ATLAS_BYTES:
                            raise RuntimeError('atlas too large')
                        textures[key] = W.pin(source)
                    except (RuntimeError, OSError):
                        missing_textures.add(key)
                packet = layer/(Path(logical).stem+'.json')
                packet.write_bytes(proc.stdout)
                admitted.append(dict(tile=logical,level=level,x=x,y=y,packet=W.pin(packet),atlas=keys,alpha_atlas=alpha_keys,
                                     triangles=count,command=op,omitted=len(data.get('omitted_parts',[])),
                                     dropped_triangles=sum(p.get('dropped_triangles',0) for p in data['parts']),
                                     approximations=data.get('omitted_parts', data.get('degradations', []))[:96]
                                     if args.game != 'fallout4' else []))
                triangles += count
                level_triangles += count
                total_bytes += len(proc.stdout)
            except (ValueError,RuntimeError,OSError) as error:
                skipped.append(dict(tile=logical,reason='freeze_or_inspect',detail=str(error)[:400]))
    path=layer/'layer.json'
    W.write_new_json(path,dict(schema=SCHEMA,game=args.game,near=[*args.grid_min,*args.grid_max],
                              bounds=list(map_bounds),tiles=admitted,textures=textures,skipped=skipped,
                              missing_textures=sorted(missing_textures),triangles=triangles,packet_bytes=total_bytes,
                              build_ms=round((time.perf_counter()-started)*1000,1)))
    return W.pin(path)
