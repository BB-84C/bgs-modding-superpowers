"""Pick a standing room view from exported opaque triangles, before GPU startup.

A placement or a surface's box is not a wall. The boxes only reject misses;
all reported distances are centre-ray intersections with the indexed geometry.
"""
from collections import Counter
from functools import lru_cache
import hashlib
import json
import math
from pathlib import Path
import struct


def _read(folder, relative, pin):
    root = folder.resolve(strict=True)
    path = (root / relative).resolve(strict=True)
    if not path.is_relative_to(root) or not 0 < pin['bytes'] <= 512 * 1024**2:
        raise ValueError('invalid camera geometry pin')
    with path.open('rb') as stream:
        raw = stream.read(pin['bytes'] + 1)
    if len(raw) != pin['bytes'] or hashlib.sha256(raw).hexdigest() != pin['sha256']:
        raise ValueError('camera geometry pin mismatch')
    return raw


def _draws(entry):
    root = Path(entry).parent
    doc = json.loads(Path(entry).read_bytes())
    if 'parts' in doc:
        if not 2 <= len(doc['parts']) <= 16:
            raise ValueError('invalid camera package set')
        parts = ((root / ('part-%d' % i), json.loads(_read(root, 'part-%d/scene.json' % i, pin)))
                 for i, pin in enumerate(doc['parts']))
    else:
        parts = [(root, doc)]
    for directory, part in parts:
        files = {f['file_id']: f for f in part['files']}
        shapes = {}
        for s in part['surfaces']:
            raster = s['material']['raster']
            if raster.get('alpha_blend') or raster.get('decal'):
                continue
            g = s['geometry']
            v = files[g['vertices']['file_id']]
            i = files[g['indices']['file_id']]
            raw = _read(directory, v['path'], v)
            if len(raw) != 20*g['vertices']['count'] or i['bytes'] != 4*g['indices']['count']:
                raise ValueError('camera geometry count mismatch')
            xyz = memoryview(raw).cast('f')
            lo = [min(xyz[k::5]) for k in range(3)]
            hi = [max(xyz[k::5]) for k in range(3)]
            shapes[s['surface_id']] = ([(x+y)*.5 for x,y in zip(lo, hi)],
                                       [(y-x)*.5 for x,y in zip(lo, hi)], (xyz, directory, i))
        for draw in part['draws']:
            shape = shapes.get(draw['surface_id'])
            if not shape:
                continue
            centre, half, buffers = shape
            m = draw['effective_world_source']
            world = [m[k]*centre[0]+m[k+1]*centre[1]+m[k+2]*centre[2]+m[k+3] for k in (0,4,8)]
            ext = [abs(m[k])*half[0]+abs(m[k+1])*half[1]+abs(m[k+2])*half[2] for k in (0,4,8)]
            yield (tuple(x-r for x,r in zip(world,ext)), tuple(x+r for x,r in zip(world,ext)),
                   draw['instance_id'], m, buffers)


def _entry(lo, hi, eye, direction, limit):
    start = 0.0
    for a,b,o,d in zip(lo,hi,eye,direction):
        if abs(d) < 1e-10:
            if not a <= o <= b:
                return None
        else:
            x, y = (a-o)/d, (b-o)/d
            if y < x:
                x,y = y,x
            if x > start:
                start = x
            if y < limit:
                limit = y
            if limit < start:
                return None
    return start


def _trace(draws):
    # Cache transformed geometry only for intersected draws. The index buffer
    # stays local to its part even if every part uses the same surface IDs.
    @lru_cache(maxsize=96)
    def geometry(index):
        _, _, _, m, (vertices, folder, pin) = draws[index]
        indices = _read(folder, pin['path'], pin)
        points = [(m[0]*x+m[1]*y+m[2]*z+m[3], m[4]*x+m[5]*y+m[6]*z+m[7], m[8]*x+m[9]*y+m[10]*z+m[11])
                  for x,y,z in zip(vertices[::5], vertices[1::5], vertices[2::5])]
        return points, indices

    def cast(nearby, eye, direction, limit):
        boxes = []
        for index in nearby:
            lo, hi = draws[index][:2]
            start = _entry(lo, hi, eye, direction, limit)
            if start is not None:
                boxes.append((start,index))
        who = None
        dx,dy,dz = direction
        for start, index in sorted(boxes):
            if start > limit:
                break
            verts, indices = geometry(index)
            for i,j,k in struct.iter_unpack('<III', indices):
                ax,ay,az = verts[i]; bx,by,bz = verts[j]; cx,cy,cz = verts[k]
                bx-=ax; by-=ay; bz-=az; cx-=ax; cy-=ay; cz-=az
                px,py,pz = dy*cz-dz*cy, dz*cx-dx*cz, dx*cy-dy*cx
                det = bx*px+by*py+bz*pz
                if abs(det) < 1e-12:
                    continue
                sx,sy,sz = eye[0]-ax, eye[1]-ay, eye[2]-az
                u = (sx*px+sy*py+sz*pz)/det
                if u < 0 or u > 1:
                    continue
                qx,qy,qz = sy*bz-sz*by, sz*bx-sx*bz, sx*by-sy*bx
                v = (dx*qx+dy*qy+dz*qz)/det
                if v < 0 or u+v > 1:
                    continue
                t = (cx*qx+cy*qy+cz*qz)/det
                if .01 <= t <= limit:
                    limit,who = t,draws[index][2]
        return limit,who
    return cast


def _eyes(view, unit, instances, roster):
    yield tuple(view['eye'])
    anchors = [r['translation'] for r in roster if 'navmeshseedmarker' in (r.get('model') or '').lower()]
    points = [r['translation'] for r in instances]
    bins = Counter((round(x/(4*unit)),round(y/(4*unit)),round(z/(2*unit))) for x,y,z in points)
    # A bounding box centre may sit between disconnected levels, outside
    # either one. Retain actual seed positions as well as occupied rooms.
    for x,y,z in sorted(anchors, key=lambda p: math.dist(p,view['eye']))[:3]:
        yield x,y,z+1.6*unit
    for (ix,iy,iz),_ in bins.most_common(3):
        for dx,dy in ((2.5,0),(-2.5,0),(0,2.5),(0,-2.5)):
            yield (4*ix+dx)*unit,(4*iy+dy)*unit,(2*iz+1.6)*unit


def choose(scene, game, previous, instances, roster):
    """Return the selected pose and comparable before/after centre-ray evidence."""
    unit = 1.0 if game=='starfield' else 70.0
    draws = list(_draws(scene))
    cast = _trace(draws)
    horizon = 14 * unit
    def nearby(eye):
        return [i for i,(lo,hi,*_) in enumerate(draws)
                if lo[0]-horizon <= eye[0] <= hi[0]+horizon and lo[1]-horizon <= eye[1] <= hi[1]+horizon
                and lo[2]-7*unit <= eye[2] <= hi[2]+7*unit]
    def sample(eye, rays, delta):
        length = math.hypot(*delta)
        return cast(rays, eye, tuple(x/length for x in delta), horizon)
    def describe(hit, fan):
        distance, who = hit
        return {'forward_m':round(distance/unit,4) if who else None, 'hit':who,
                'blocked_2m':bool(who and distance <= 2*unit),
                'visible_instances':len({obj for _,obj in fan if obj})}
    old = tuple(previous['eye'])
    direction = tuple(b-a for a,b in zip(old,previous['look_at']))
    if not math.hypot(*direction):
        raise ValueError('interior view has no forward direction')
    steps = 24
    old_rays = nearby(old)
    old_sector = []
    dx, dy, dz = direction
    for i in range(-3, 4):
        angle = i*math.tau/steps
        old_sector.append(sample(old, old_rays, (dx*math.cos(angle)-dy*math.sin(angle),
                                                 dx*math.sin(angle)+dy*math.cos(angle), dz)))
    before = describe(old_sector[3], old_sector)
    best, pose, after = None,previous,before
    inspected = 0
    headings = [(math.cos(i*math.tau/steps),math.sin(i*math.tau/steps),-.12) for i in range(steps)]
    for eye in dict.fromkeys(_eyes(previous,unit,instances,roster)):
        rays = nearby(eye)
        floor,base = cast(rays,eye,(0,0,-1),3*unit)
        if not base or not .95*unit <= floor <= 2.5*unit:
            continue
        ceiling, roof = cast(rays,eye,(0,0,1),6*unit)
        if ceiling < .3*unit:
            continue
        sweep = [sample(eye,rays,d) for d in headings]
        if min(x[0] for x in sweep) < .35*unit:
            continue
        inspected += 1
        for i,(dx,dy,dz) in enumerate(headings):
            fan = [sweep[(i+k)%steps] for k in range(-3,4)]
            metric = describe(sweep[i],fan)
            if metric['blocked_2m'] or metric['visible_instances'] < 2:
                continue
            score = (sum(t>=2*unit for t,_ in fan), metric['visible_instances'], bool(roof),
                     sum(min(t/unit,8) for t,who in fan if who), -math.dist(eye,old))
            if best is None or score > best:
                best,after = score,metric
                pose = dict(previous,eye=list(eye),look_at=[a+b*6*unit for a,b in zip(eye,(dx,dy,dz))])
    return pose, {'method':'opaque-triangle-centre-ray-v1', 'units_per_m':unit,
                  'previous_camera':previous, 'before':before, 'after':after,
                  'standing_points':inspected, 'changed':pose!=previous}
