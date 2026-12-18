"""Opt-in fixed-world object LOD from shipped Starfield composite NIFs.

The generated file name groups slices, not placements. Transform only the native
mesh decoder's vertices, then use their world-space bounds for near exclusion.
"""
import base64
from concurrent.futures import ThreadPoolExecutor
import json
import math
import starfield_cache as SFC
import re
import struct
import subprocess
import time
from pathlib import Path

SCHEMA = 'bgs-scene-starfield-composites/v1'
MAX_MODELS = 160
MAX_TRIANGLES = 180000
MAX_GEOMETRY = 12 * 1024 * 1024
MAX_PAGES = 64 * 1024 * 1024
MAX_PROBES = 256
MAX_DIAGNOSTIC_BYTES = 16 * 1024 * 1024
# A far family is decoded once at level 3; closer families prefer the next
# finer prebuilt group. Do not combine overlapping levels of the same family.
REFINE_RADIUS = 220.0
FAR_RADIUS = 1150.0


def catalog(names, terrain):
    world = Path(terrain).stem.lower()
    prefix = 'meshes/lod/generated/composite/' + world + '/'
    groups = {}
    for name in sorted(n for n in names if n.startswith(prefix)):
        match = re.fullmatch(r'([a-z0-9_-]+)_-?\d+_-?\d+_lod_([23])_cell\d+\.nif',name[len(prefix):])
        if match:
            groups.setdefault(match[1],{}).setdefault(int(match[2]),[]).append(name)
    return groups


def overlaps(bounds, grid):
    x0,y0,x1,y1 = grid
    return (bounds[0] < (x1+1)*100 and bounds[2] > x0*100 and
            bounds[1] < (y1+1)*100 and bounds[3] > y0*100)


def distance(bounds, grid):
    x0,y0,x1,y1 = grid
    return math.hypot(max(0,x0*100-bounds[2],bounds[0]-(x1+1)*100),
                      max(0,y0*100-bounds[3],bounds[1]-(y1+1)*100))


def surface(shape):
    positions, indices, uvs = shape['positions'],shape['indices'],shape['uvs']
    matrix = shape['world_matrix']
    if (not 3 <= len(positions) <= 65536 or len(uvs) != len(positions) or not indices or
            len(indices)%3 or len(indices)>MAX_TRIANGLES*3 or len(matrix)!=16 or
            any(type(i) is not int or not 0 <= i < len(positions) for i in indices)):
        raise ValueError('invalid composite triangle streams')
    out = bytearray()
    x0=y0=z0=math.inf
    x1=y1=z1=-math.inf
    for point,uv in zip(positions,uvs):
        x,y,z = (sum(matrix[4*i+j]*point[j] for j in range(3)) + matrix[4*i+3] for i in range(3))
        if not all(math.isfinite(v) and abs(v)<=1e6 for v in (x,y,z,*uv)):
            raise ValueError('invalid composite coordinate')
        x0,y0,z0=min(x0,x),min(y0,y),min(z0,z)
        x1,y1,z1=max(x1,x),max(y1,y),max(z1,z)
        out.extend(struct.pack('<5f',x,z,-y,*uv))
    out.extend(struct.pack('<%dI'%len(indices),*indices))
    return dict(bounds=[x0,y0,x1,y1],z=[z0,z1],vertices=len(positions),triangles=len(indices)//3,blob=out)


def _decode(exe,root,logical):
    p = subprocess.run([str(exe),'inspect-diagnostic-scene','--game','starfield','--root',str(root),
                        '--model','m',logical,'0','--place','p','m','0','0','0','0','0','0','1','--json'],
                       capture_output=True,timeout=25,creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
    if not p.stdout or len(p.stdout)>MAX_DIAGNOSTIC_BYTES:
        raise ValueError('invalid diagnostic size')
    doc=json.loads(p.stdout)
    if not doc.get('ok'):
        raise ValueError((doc.get('error') or {}).get('code','diagnostic failed'))
    return [surface(row) for row in doc['data']['scene']['surfaces']]


def _color(name):
    return 'textures/'+name[len('meshes/'):-4]+'_color.dds'


def build(root, out, terrain, grid, names, freeze, diagnostic, *, stream=False, cache=None, overview_bounds=None):
    import bgs_scene_worker as W
    started=time.monotonic()
    groups=catalog(names,terrain)
    errors=[]
    probes=hits=0
    revision=SFC.digest(terrain,SFC.file_hash(diagnostic),SFC.file_hash(__file__)) if cache else None
    def decode(paths):
        nonlocal probes,hits
        paths=paths[:max(0,MAX_PROBES-probes)]
        probes+=len(paths)
        if not paths:
            return {}
        freeze(paths)
        # Dependency hints only. The native diagnostic owns all mesh decoding,
        # root membership, transforms and bounds; never treat a hash as geometry.
        hints={name:set() for name in paths}
        for name in paths:
            p=root/name
            if p.is_file() and p.stat().st_size<=1<<20:
                for token in re.findall(rb'[0-9a-fA-F]{20}[\\/][0-9a-fA-F]{20}',p.read_bytes()):
                    hints[name].add('geometries/'+token.decode().replace('\\','/').lower()+'.mesh')
        freeze(sorted(set().union(*hints.values())))
        rows={}
        def one(name):
            try:
                entry=None
                if cache and hints[name] and all((root/n).is_file() for n in hints[name]):
                    key=SFC.digest(revision,name,SFC.file_hash(root/name),
                                   [(n,SFC.file_hash(root/n)) for n in sorted(hints[name])])
                    entry=cache/'composites'/key
                    saved=SFC.read(entry)
                    if saved:
                        return [dict(s,blob=base64.b64decode(s['blob'],validate=True)) for s in saved], True, None
                decoded=_decode(diagnostic,root,name)
                if entry:
                    SFC.publish(entry,[dict(s,blob=base64.b64encode(s['blob']).decode()) for s in decoded])
                return decoded,False,None
            except (ValueError,KeyError,IndexError,OSError,subprocess.TimeoutExpired) as exc:
                return [],False,str(exc)[:100]
        with ThreadPoolExecutor(max_workers=4) as pool:
            for name,(decoded,hit,error) in zip(paths,pool.map(one,paths)):
                if error:
                    errors.append(dict(path=name,reason=error))
                else:
                    rows[name]=decoded
                    hits+=int(hit)
        return rows

    if overview_bounds is not None:
        # The map frames the entire overlay. No proximity test needs the coarse
        # pass: decode each family once, except for missing/failed fine leaves.
        fine=decode([name for group in groups.values() for name in group.get(2,[])])
        coarse=decode([name for group in groups.values() if not group.get(2)
                       or not all(fine.get(n) for n in group[2]) for name in group.get(3,[])])
    else:
        coarse = decode([name for group in groups.values() for name in group.get(3,[])])
        refine=[]
        for family,levels in groups.items():
            closest=min((distance(s['bounds'],grid) for path in levels.get(3,[]) for s in coarse.get(path,[])),
                        default=0.0)
            if 2 in levels and closest<=REFINE_RADIUS:
                refine.extend(levels[2])
        fine=decode(refine)
    candidates=[]
    excluded=0
    for family,levels in groups.items():
        level=2 if 2 in levels and all(fine.get(n) for n in levels[2]) else 3
        for name in levels.get(level,[]):
            for s in (fine if level==2 else coarse).get(name,[]):
                if overview_bounds is not None:
                    if not overlaps(s['bounds'], overview_bounds):
                        continue
                elif not stream and overlaps(s['bounds'],grid):
                    excluded+=1
                    continue
                d=distance(s['bounds'],grid)
                if overview_bounds is not None or d<=FAR_RADIUS:
                    candidates.append((d,name,level,s))
    # Tall silhouettes win a tie; budgets are enforced before writing GPU streams.
    candidates.sort(key=lambda row:(row[0],-row[3]['z'][1],row[1]))
    freeze(sorted({_color(n) for _,n,_,_ in candidates[:MAX_MODELS]}))
    payload=bytearray()
    rows=[]
    pages={}
    triangle_count=page_bytes=limited=0
    for _,name,level,s in candidates:
        if len(rows)>=MAX_MODELS or len(payload)+len(s['blob'])>MAX_GEOMETRY or triangle_count+s['triangles']>MAX_TRIANGLES:
            limited+=1
            continue
        color=_color(name)
        path=root/color
        if color not in pages and path.is_file() and 148 <= path.stat().st_size <= 8*1024*1024:
            with path.open('rb') as f:
                header=f.read(148)
            height,width=struct.unpack_from('<II',header,12)
            # Conservative uncompressed RGBA + mip upper bound, even for BC pages.
            charge=width*height*6
            if header[:4]==b'DDS ' and 1<=max(width,height)<=2048 and min(width,height)>0 and page_bytes+charge<=MAX_PAGES:
                pages[color]=W.pin(path)
                page_bytes+=charge
        rows.append(dict(name=name,level=level,bounds=s['bounds'],z=s['z'],offset=len(payload),
                         vertices=s['vertices'],triangles=s['triangles'],color=color if color in pages else None))
        triangle_count+=s['triangles']
        payload.extend(s['blob'])
    binary=out/'starfield-composites.bin'
    binary.write_bytes(payload)
    stats=dict(source='starfield-composite',families=len(groups),probes=probes,cacheHits=hits,nearExcluded=excluded,
               budgetExcluded=limited,decodeFailures=len(errors),examples=errors[:3],geometryBytes=len(payload),
               colorBudgetBytes=page_bytes,build_s=round(time.monotonic()-started,3))
    return W.write_new_json(out/'starfield-composites.json',dict(schema=SCHEMA,rows=rows,pages=pages,
                         geometry=W.pin(binary) if rows else None,stats=stats))
