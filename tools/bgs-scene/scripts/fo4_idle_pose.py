"""Read a static humanoid idle endpoint (64LE HKX v11 FO4 / v8 Skyrim SE).

Only the normal, rigid, 16-bit scalar / 40-bit quaternion spline dialect
measured in both human clips. No SDK, playback, events or extracted motion.
See docs/idle-pose-research.md for the format notes and sample inventory.
"""
import hashlib
import math
import struct

RIG_NIF = 'meshes/actors/character/characterassets/skeleton.nif'
RIG = RIG_NIF[:-3] + 'hkx'
CLIPS = {sex: 'meshes/actors/character/animations/mt/neutral/' + folder + 'posea_idle1.hkx'
         for sex, folder in [('Male',''), ('Female','female/')]}
IDENTITY = (1.,0.,0.,0., 0.,1.,0.,0., 0.,0.,1.,0.)
MAX_BYTES = 8 << 20


def require(condition, why):
    if not condition:
        raise ValueError(why)


def read(data, fmt, at):
    layout = struct.Struct('<'+fmt)
    require(0 <= at <= len(data)-layout.size, 'truncated HKX field')
    return layout.unpack_from(data, at)


def text(data, at):
    require(0 <= at < len(data), 'missing string pointer')
    end = data.find(b'\0', at, at+128)
    require(end > at and all(32 <= x < 127 for x in data[at:end]), 'invalid bone/class name')
    return data[at:end].decode('ascii')


class Pack:
    """Resolve only intra-data pointers and instantiated class names, as offsets."""
    def __init__(self, raw):
        require(208 <= len(raw) <= MAX_BYTES and raw[:8] == bytes.fromhex('57e0e05710c0c010')
                and raw[16:20] == bytes.fromhex('08010001') and read(raw,'I',20)[0] == 3,
                'unsupported packfile (expected 64LE)')
        self.version = read(raw,'I',12)[0]
        if self.version == 8 and raw[40:55] == b'hk_2010.2.0-r1\0':
            table, stride = 64,48
        elif self.version == 11 and raw[40:55] == b'hk_2014.1.0-r1\0':
            table, stride = 80,64
        else:
            raise ValueError('unsupported HKX SDK or version')
        section = table + 2*stride
        require(raw[table:table+14] == b'__classnames__' and raw[section:section+8] == b'__data__',
                'unknown HKX sections')
        names, size = read(raw,'II',table+20)
        start, local, global_, virtual, end, _, length = read(raw,'7I',section+20)
        require(section+stride <= names < names+size <= start and 0 < local <= global_ <= virtual <= end <= length
                and start+length <= len(raw), 'invalid HKX section range')
        names = raw[names:names+size]
        self.data = raw[start:start+local]
        self.ptr, self.classes = {}, {}
        for begin, stop, step in [(local,global_,8), (global_,virtual,12), (virtual,end,12)]:
            for offset in range(start+begin,start+stop-step+1,step):
                row = read(raw, 'II' if step==8 else 'III', offset)
                src, dst = row[0], row[-1]
                if src == 0xffffffff:
                    break
                require(src < local, 'source fixup outside data')
                if begin == virtual:
                    require(row[1] == 0, 'unexpected class section')
                    self.classes.setdefault(text(names, dst), []).append(src)
                else:
                    require(src+8 <= local and dst < local and (step==8 or row[1]==2)
                            and src not in self.ptr, 'invalid object fixup')
                    self.ptr[src] = dst

    def one(self, name):
        candidates = self.classes.get(name, [])
        require(len(candidates)==1, 'expected one '+name)
        return candidates[0]

    def string(self, field):
        return text(self.data, self.ptr.get(field,-1))

    def array(self, field, stride, max_count=1024):
        at = self.ptr.get(field, -1)
        count, capacity = read(self.data, 'II', field+8)
        require(0 < count <= min(max_count,capacity & 0x3fffffff) and 0 <= at <= len(self.data)-count*stride,
                'invalid HKX array')
        return at, count


def transform(t, q):
    norm = math.hypot(*q)
    require(.99 < norm < 1.01 and all(math.isfinite(x) and abs(x)<10000 for x in t), 'invalid bone transform')
    x,y,z,w = (component/norm for component in q)
    return (1-2*(y*y+z*z), 2*(x*y-w*z), 2*(x*z+w*y), t[0],
            2*(x*y+w*z), 1-2*(x*x+z*z), 2*(y*z-w*x), t[1],
            2*(x*z-w*y), 2*(y*z+w*x), 1-2*(x*x+y*y), t[2])


def multiply(a,b):
    return tuple(sum(a[4*r+k]*b[4*k+c] for k in range(3)) + (a[4*r+3] if c==3 else 0.)
                 for r in range(3) for c in range(4))


def inverse(rigid):
    return tuple(rigid[4*c+r] if c<3 else -sum(rigid[4*k+r]*rigid[4*k+3] for k in range(3))
                 for r in range(3) for c in range(4))


def world_matrices(parents, transforms):
    world = []
    for i, (parent, local) in enumerate(zip(parents, transforms, strict=True)):
        # SE has a second root for Camera3rd. Never attach it to the tail
        # of the first hierarchy by accidentally treating -1 as a Python index.
        require(-1<=parent<i, 'invalid bone ancestry')
        world.append(multiply(world[parent], local) if parent>=0 else local)
    return world


def unpack_rotation(raw):
    require(len(raw)==5, 'truncated quaternion')
    value = int.from_bytes(raw, 'little')
    components = [(((value >> shift) & 4095)-2047)/(2047*math.sqrt(2)) for shift in (0,12,24)]
    square = 1.-sum(c*c for c in components)
    require(square>=0., 'bad omitted component')
    components.insert((value>>36)&3, math.copysign(math.sqrt(square), -1 if value & (1<<38) else 1))
    return tuple(components)


def first_block(data, tracks, mask_bytes=None):
    """A clamped B-spline evaluates to its first control point at the left knot.

    Account for *all* control points to reach the following track. Reject
    unsupported masks instead of guessing a new byte boundary after them.
    """
    cursor = 4*tracks if mask_bytes is None else mask_bytes
    require(0 < tracks <= 1024 and 4*tracks <= cursor <= len(data), 'bad track mask table')

    def take(size):
        nonlocal cursor
        pos = cursor
        cursor += size
        require(cursor <= len(data), 'truncated curve payload')
        return pos

    def curve():
        last, degree = read(data, 'HB', take(3))
        require(degree <= last < 256 and degree<=3, 'unsupported spline order')
        count = last+degree+2
        offset = take(count)
        knots = data[offset:offset+count]
        require(knots[:degree+1] == bytes(degree+1) and all(a<=b for a,b in zip(knots,knots[1:])),
                'invalid clamped spline')
        return last+1

    poses = []
    for track in range(tracks):
        quant, position, rotation, scale = read(data, '4B', track*4)
        require(quant == 0x45 and not scale and not position&0x88 and not (position & (position>>4)),
                'unsupported track quantization or mask')
        points = curve() if position&0x70 else 0
        take(-cursor % 4)
        xyz = [0.,0.,0.]
        ranges = []
        for axis in range(3):
            if position & (16<<axis):
                low,high = read(data,'ff',take(8))
                require(low <= high, 'invalid translation bounds')
                ranges.append((axis,low,high))
            elif position & (1<<axis):
                xyz[axis] = read(data,'f',take(4))[0]
        values = take(points*len(ranges)*2)
        for k,(axis,low,high) in enumerate(ranges):
            xyz[axis] = low+(high-low)*read(data,'H',values+2*k)[0]/65535.
        take(-cursor % 4)
        quat = (0.,0.,0.,1.)
        if rotation:
            count = curve() if rotation&0xf0 else 1
            start = take(5*count)
            quat = unpack_rotation(data[start:start+5])
            take(-cursor % 4)
        poses.append(transform(xyz,quat))
    require(cursor == len(data), 'track extent does not match block offset')
    return poses


def decode(rig_bytes, animation_bytes):
    rig, clip = Pack(rig_bytes), Pack(animation_bytes)
    anim, binding = clip.one('hkaSplineCompressedAnimation'), clip.one('hkaAnimationBinding')
    skyrim = rig.version == 8
    require(clip.version==rig.version and clip.ptr.get(binding+24) == anim
            and read(clip.data,'B',binding+(64 if skyrim else 80))[0]==0,
            'unbound or additive animation')
    original = clip.string(binding+16)
    candidates = [s for s in rig.classes.get('hkaSkeleton', []) if rig.string(s+16)==original]
    require(len(candidates)==1, 'expected one matching animation skeleton')
    s = candidates[0]
    indices,n = rig.array(s+24, 2)
    bones,bone_count = rig.array(s+40, 16)
    rest,rest_count = rig.array(s+56, 48)
    require(n==bone_count==rest_count, 'inconsistent skeleton arrays')
    names = [rig.string(bones+i*16) for i in range(n)]
    require(len({name.lower() for name in names})==n and names[0]==original, 'ambiguous skeleton')
    parents = read(rig.data, str(n)+'h', indices)
    reference = []
    for i in range(n):
        row = read(rig.data, '12f', rest+48*i)
        require(all(abs(x-1)<.001 for x in row[8:11]), 'non-rigid reference scale')
        reference.append(transform(row[:3], row[4:8]))
    kind, duration, tracks, floats = read(clip.data, 'IfII', anim+16)
    frames, blocks, block_frames, mask_bytes = read(clip.data, '4I', anim+56)
    require(kind==(5 if skyrim else 3) and tracks<=n and 0<=floats<=(8 if skyrim else 0)
            and math.isfinite(duration) and duration>0 and frames>0 and 0<block_frames<=256
            and mask_bytes==4*tracks+floats, 'unsupported spline header')
    # SE writes an empty mapping for the full, in-order humanoid skeleton.
    if skyrim and tracks==n and read(clip.data, 'I', binding+40)[0]==0:
        mapped, bone_ids = tracks, range(tracks)
    else:
        mapping,mapped = clip.array(binding+32,2)
        bone_ids = read(clip.data, str(mapped)+'h', mapping)
    require(mapped==tracks and len(set(bone_ids))==tracks and min(bone_ids)>=0 and max(bone_ids)<n,
            'bad track-to-bone map')
    starts,nb = clip.array(anim+88,4)
    ends,nf = clip.array(anim+104,4)
    blob,size = clip.array(anim+152,1,MAX_BYTES)
    require(blocks==nb==nf and read(clip.data,'I',starts)[0]==0, 'bad block index')
    stop = read(clip.data,'I',ends)[0]
    require(0 < stop <= (read(clip.data,'I',starts+4)[0] if nb>1 else size) <= size, 'bad first block end')
    pose = reference.copy()
    for bone,local in zip(bone_ids, first_block(clip.data[blob:blob+stop],tracks,mask_bytes)):
        if bone:  # placement is authoritative for root motion
            pose[bone] = local
    bind, idle = world_matrices(parents,reference), world_matrices(parents,pose)
    return {name:multiply(b,inverse(a)) for name,a,b in zip(names,bind,idle)}


def prepare(actors, freeze, *, game='fallout4'):
    """Freeze and decode each distinct clip once. Cache only within this build."""
    skyrim = game in ('skyrim-ng','skyrim-se-classic')
    if skyrim:
        prefix = 'meshes/actors/character/'
        clips = {sex:prefix+'animations/'+sex.lower()+'/mt_idle.hkx' for sex in CLIPS}
        rigs = {clips['Male']:prefix+'character assets/skeleton.hkx',
                clips['Female']:prefix+'character assets female/skeleton_female.hkx'}
        # An ACHR can also be a creature. Do not apply a human clip to its skin.
        eligible = [a for a in actors if a.get('sex') in clips and any(
            p['model'].startswith((prefix+'character assets/',prefix+'character assets female/'))
            or p['part']=='outfit' and 32 in p.get('slots', ()) for p in a.get('parts',()))]
    else:
        clips = CLIPS
        rigs = {clip:RIG for clip in clips.values()}
        eligible = [a for a in actors if (a.get('appearance') or {}).get('skeleton') == RIG_NIF
                    and a.get('sex') in clips and a.get('parts')]
    if not eligible:
        return {}
    wanted = {clips[a['sex']] for a in eligible}
    try:
        root = freeze(sorted(wanted | {rigs[path] for path in wanted}))
    except (RuntimeError, OSError, ValueError):
        for actor in eligible:
            actor['idle'] = dict(status='actor_idle_pose_partial', reason='idle assets unavailable')
        return {}
    def load(path):
        with (root/path).open('rb') as f:
            data = f.read(MAX_BYTES+1)
        require(len(data)<=MAX_BYTES, 'oversized HKX')
        return data
    poses, notes = {}, {}
    for clip in wanted:
        try:
            raw, anim = load(rigs[clip]), load(clip)
            poses[clip] = decode(raw,anim)
            notes[clip] = dict(status='actor_idle_pose', frame=0, clip=clip, bones=len(poses[clip]),
                               rig_sha256=hashlib.sha256(raw).hexdigest(),clip_sha256=hashlib.sha256(anim).hexdigest())
        except (ValueError,OSError) as exc:
            notes[clip] = dict(status='actor_idle_pose_partial', clip=clip,
                               reason='missing HKX input' if isinstance(exc,OSError) else str(exc))
    selected = {}
    for actor in eligible:
        clip = clips[actor['sex']]
        actor['idle'] = notes[clip].copy()
        if clip in poses:
            for part in actor['parts']:
                selected[part['model']] = poses[clip]
    return selected


def mark_partial(actors, notes):
    """Retain native bone fallback diagnostics by part, not just by clip."""
    partial = {}
    for row in notes:
        if isinstance(row, str) and ':actor_idle_pose_partial:' in row:
            model, reason = row.split(':actor_idle_pose_partial:', 1)
            partial.setdefault(model, []).append(reason)
    for actor in actors:
        if 'idle' not in actor:
            continue
        for part in actor['parts']:
            if part['model'] in partial:
                part['idle_partial'] = partial[part['model']]
                actor['idle']['status'] = 'actor_idle_pose_partial'
