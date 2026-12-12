"""Skyrim SE's authored tree list, four-cell tree blocks and billboard atlas."""
import math
import re
import struct
from pathlib import Path

GAMES = ('skyrim-se-classic', 'skyrim-ng')
SCHEMA = 'bgs-scene-tree-lod/v1'
LIST_ROW = struct.Struct('<I6fI')
TREE_ROW = struct.Struct('<5fIII')
MAX_TILES = 1024
MAX_ROWS = 100_000


def read_list(raw):
    if len(raw) < 4:
        raise ValueError('truncated LST count')
    count, = struct.unpack_from('<I', raw)
    if not 0 < count <= 2048 or len(raw) != 4 + count * LIST_ROW.size:
        raise ValueError('invalid LST extent')
    result = {}
    for key, width, height, u0, v0, u1, v1, _ in LIST_ROW.iter_unpack(raw[4:]):
        if (key in result or not all(math.isfinite(v) for v in (width,height,u0,v0,u1,v1))
            or not 0 < width <= 32768 or not 0 < height <= 32768
            or not (-0.004 <= u0 < u1 <= 1.004 and -0.004 <= v0 < v1 <= 1.004)):
            raise ValueError('invalid LST species dimensions or atlas rectangle')
        result[key] = (width,height,u0,v0,u1,v1)
    return result


def read_block(raw, species, gx, gy):
    if len(raw) < 4 or len(raw) > 8*1024**2:
        raise ValueError('invalid BTT extent')
    groups, = struct.unpack_from('<I', raw)
    if groups > 4096 or groups > (len(raw)-4)//8:
        raise ValueError('too many BTT groups')
    cursor = 4
    rows = []
    for _ in range(groups):
        if cursor+8 > len(raw):
            raise ValueError('truncated BTT group')
        key, count = struct.unpack_from('<II',raw,cursor)
        cursor += 8
        end = cursor + count * TREE_ROW.size
        # Stock BTT repeats a species in multiple consecutive leaf runs.
        if key not in species or count > 16384 or end > len(raw):
            raise ValueError('invalid BTT group reference or extent')
        for x,y,z,yaw,scale,ref,_a,_b in TREE_ROW.iter_unpack(raw[cursor:end]):
            if (not all(math.isfinite(v) for v in (x,y,z,yaw,scale)) or not 0 < scale <= 16
                or not gx*4096-128 <= x < (gx+4)*4096+128
                or not gy*4096-128 <= y < (gy+4)*4096+128 or abs(z)>200_000):
                raise ValueError('BTT entry outside authored tile or projection limits')
            rows.append([x,y,z,key,scale,ref])
        cursor=end
    if cursor != len(raw):
        raise ValueError('trailing BTT bytes')
    return rows


def tile_coordinates(bounds):
    x0,y0,x1,y1=bounds
    if not (0<=x1-x0<256 and 0<=y1-y0<256):
        raise ValueError('invalid tree coverage')
    return [(x,y) for x in range(x0//4*4,x1+1,4) for y in range(y0//4*4,y1+1,4)]


def build(args, out, root, bounds, near, materialize, *, overview=False):
    import bgs_scene_worker as W
    if args.game not in GAMES:
        return None
    world=args.worldspace_name.casefold()
    if not re.fullmatch('[a-z0-9_]{1,96}',world):
        return None
    output=Path(out)/'tree-lod'
    output.mkdir()
    mesh=f'meshes/terrain/{world}/trees/{world}'
    atlas=f'textures/terrain/{world}/trees/{world}treelod.dds'
    coords=tile_coordinates(bounds)
    cx,cy=(near[0]+near[2])/2,(near[1]+near[3])/2
    coords.sort(key=lambda p:((p[0]+2-cx)**2+(p[1]+2-cy)**2,p))
    common=[mesh+'.lst',atlas]
    materialize(common)
    skipped=[]; rows=[]; species={}; count=0; atlas_pin=None
    try:
        lst=root/common[0]; image=root/atlas
        if lst.stat().st_size > 65540 or image.stat().st_size > 32*1024**2:
            raise ValueError('tree list or atlas exceeds input budget')
        species=read_list(lst.read_bytes())
        raw=image.read_bytes()
        if len(raw)<128 or raw[:4]!=b'DDS ' or not all(0 < x <= 4096 for x in struct.unpack_from('<II',raw,12)):
            raise ValueError('invalid or oversized tree atlas')
        png=W._png_from_uncompressed_dds(raw)
        if png is not None:
            image=output/'atlas.png'; image.write_bytes(png)
        atlas_pin=W.pin(image)
    except (ValueError,OSError) as exc:
        skipped.append(dict(reason='tree_list_or_atlas',detail=str(exc)[:180]))
    if atlas_pin:
        files={(x,y):f'{mesh}.4.{x}.{y}.btt' for x,y in coords[:MAX_TILES]}
        materialize(list(files.values()))
        for (x,y),name in files.items():
            source=root/name
            if not source.is_file():
                continue  # no authored trees in that tile
            try:
                if source.stat().st_size>8*1024**2:
                    raise ValueError('BTT exceeds input budget')
                tile=read_block(source.read_bytes(),species,x,y)
            except (ValueError,OSError) as exc:
                skipped.append(dict(tile=[x,y],reason='tree_block',detail=str(exc)[:180]))
                continue
            points=[]
            for px,py,pz,key,scale,ref in tile:
                cell=(math.floor(px/4096),math.floor(py/4096))
                if not (bounds[0]<=cell[0]<=bounds[2] and bounds[1]<=cell[1]<=bounds[3]):
                    continue
                if not getattr(args,'interactive',False) and near[0]<=cell[0]<=near[2] and near[1]<=cell[1]<=near[3]:
                    continue
                points.append([round(px,3),round(py,3),round(pz,3),key,round(scale,5),ref])
            if count+len(points)>MAX_ROWS:
                skipped.append(dict(tile=[x,y],reason='tree_instance_budget'))
                continue
            if points:
                rows.append(dict(tile=[x,y],points=points))
                count+=len(points)
        if len(coords)>MAX_TILES:
            skipped.append(dict(reason='tree_tile_budget',omitted=len(coords)-MAX_TILES))
    path=output/'trees.json'
    W.write_new_json(path,dict(schema=SCHEMA,game=args.game,atlas=atlas_pin,bounds=bounds,overview=overview,
                              species={str(key):value for key,value in species.items()},tiles=rows,count=count,
                              skipped=skipped[:128]))
    return W.pin(path)
