"""Freeze native object-LOD packets and their authored diffuse atlases for one overview."""
import json
import re
from pathlib import Path

SCHEMA = 'bgs-scene-object-lod-layer/v1'
PACKET_BYTES = 16 * 1024**2
TOTAL_BYTES = 192 * 1024**2
TRIANGLES = 1_800_000


def object_key(world, level, x, y):
    return f'meshes/terrain/{world}/objects/{world}.{level}.{x}.{y}.bto'


def atlas_keys(data):
    sources = [*data.get('parts', []), *(data.get('texture_sets') or []), data.get('atlas') or {}]
    return sorted({keys[0] for row in sources if (keys := row.get('texture_keys')) and isinstance(keys[0],str)
                   and keys[0].startswith('textures/') and keys[0].endswith('.dds') and '..' not in keys[0].split('/')})


def build(args, out, root, index, plan, map_bounds):
    import bgs_scene_worker as W
    layer = Path(out) / 'object-lod'
    layer.mkdir()
    admitted, skipped, textures = [], [], {}
    missing_textures = set()
    triangles = total_bytes = 0
    for level, coords in plan.items():
        for x,y in coords:
            logical = object_key(args.worldspace_name,level,x,y)
            if logical not in index.found and not (args.data_dir/logical).is_file():
                continue  # Unauthored world texture is empty rather than an inspection failure.
            try:
                if not (root/logical).is_file():
                    if logical in index.found:
                        index.extract(root,logical)
                    else:
                        import shutil
                        (root/logical).parent.mkdir(parents=True,exist_ok=True)
                        shutil.copyfile(args.data_dir/logical,root/logical)
                options = ['inspect-objects', 'inspect-objects-partial'] if args.game == 'fallout4' else ['inspect-objects']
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
                if not count or triangles+count > TRIANGLES or total_bytes+len(proc.stdout)>TOTAL_BYTES:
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
                            source=index.extract(root,key)
                        texture = W._png_from_uncompressed_dds(source.read_bytes())
                        if texture is not None:
                            source = layer/f'atlas-{len(textures)}.png'
                            source.write_bytes(texture)
                        if source.stat().st_size > 32*1024**2:
                            raise RuntimeError('atlas too large')
                        textures[key] = W.pin(source)
                    except (RuntimeError, OSError):
                        missing_textures.add(key)
                packet = layer/(Path(logical).stem+'.json')
                packet.write_bytes(proc.stdout)
                admitted.append(dict(tile=logical,level=level,x=x,y=y,packet=W.pin(packet),atlas=keys,alpha_atlas=alpha_keys,
                                     triangles=count,command=op,omitted=len(data.get('omitted_parts',[]))))
                triangles += count
                total_bytes += len(proc.stdout)
            except (ValueError,RuntimeError,OSError) as error:
                skipped.append(dict(tile=logical,reason='freeze_or_inspect',detail=str(error)[:400]))
    path=layer/'layer.json'
    W.write_new_json(path,dict(schema=SCHEMA,game=args.game,near=[*args.grid_min,*args.grid_max],
                              bounds=list(map_bounds),tiles=admitted,textures=textures,skipped=skipped,
                              missing_textures=sorted(missing_textures),triangles=triangles,packet_bytes=total_bytes))
    return W.pin(path)
