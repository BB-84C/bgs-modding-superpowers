"""Static human Relaxed_Idle endpoint from Starfield's RIG/AF v5, not HKX.

The skeleton NIF supplies the actual parent transforms. AF supplies local
rotation deltas and parent-space offsets keyed by the corresponding RIG
bone name. The narrow format contract is documented in starfield-idle.md.
"""
import hashlib
import math
import re
import struct

HUMAN = 'meshes/actors/human/'
MALE = HUMAN + 'characterassets/skeleton.nif'
FEMALE = HUMAN + 'characterassets/female/skeleton.nif'
CLIPS = {key: HUMAN + 'animations/melee/unarmed/' + directory + 'relaxed_idle.af'
         for key, directory in ((MALE, ''), (FEMALE, 'female/'))}
IDENTITY = (1.,0.,0.,0., 0.,1.,0.,0., 0.,0.,1.,0.)
LIMIT = 2 << 20


def check(valid, reason):
    if not valid:
        raise ValueError(reason)


def rotation(residuals, prefix):
    # Prefix: signed seven bits per component, plus one precision selector.
    xyz = []
    for residual, raw in zip(residuals, prefix):
        coarse = (raw & 63) - (raw & 64)
        xyz.append((coarse*256 + residual*(8 if raw & 128 else 1)) / (16384*math.sqrt(2)))
    w2 = 1 - sum(d*d for d in xyz)
    check(w2 >= 0, 'AF rotation outside unit sphere')
    xyz.insert(prefix[3] >> 6, math.sqrt(w2))
    x,y,z,w = xyz
    return (1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w), 0.,
            2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w), 0.,
            2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y), 0.)


def tracks(data, count, coarse, fine):
    check(64 <= len(data) <= LIMIT, 'AF size')
    flags,version,n,frames,atlas,fill,preamble = struct.unpack_from('<I6H', data, 36)
    check(version == 5 and flags in (0,4) and 0 < count == n <= 255 and frames > 0
          and not fill and atlas == 2, 'unsupported AF layout')
    width = 2 if flags & 4 else 1
    at = 64 + preamble

    def take(size):
        nonlocal at
        start = at
        at += size
        check(at <= len(data), 'truncated AF block')
        return data[start:at]

    # Only the no-gap atlas used by both human idles is supported.
    check(take(2) == bytes([0,count]), 'AF sparse track map')
    result = []
    for _ in range(n):
        nr,runs_r,nt,runs_t,scale,priority = take(6)
        check(not scale and not priority and nr <= frames and nt <= frames
              and runs_r <= nr and runs_t <= nt, 'unsupported AF channel')
        if width == 2 and (nr or nt):
            take(at % 2)
        for size in (nr,nt):
            if size:
                keys = struct.unpack('<'+str(size)+('H' if width==2 else 'B'), take(size*width))
                check(keys[0]==0 and keys[-1]<frames and all(a<b for a,b in zip(keys,keys[1:])),
                      'bad AF key times')
        entries, prefixes = take(3*nr), take(4*runs_r)
        check(sum((x&63)+1 for x in prefixes[3::4]) == nr, 'bad AF rotation runs')
        delta = rotation(struct.unpack_from('<3b',entries), prefixes[:4]) if nr else IDENTITY
        if nt:
            entries = take(3*nt)
            take(at % 2)
            prefixes = take(8*runs_t)
            lengths = [row[3] for row in struct.iter_unpack('<4H',prefixes)]
            check(all(lengths) and sum(lengths)==nt, 'bad AF translation runs')
            delta = list(delta)
            delta[3::4] = [a*coarse + b*fine for a,b in zip(struct.unpack_from('<3h',prefixes),
                                                            struct.unpack_from('<3b',entries))]
            check(all(abs(x) <= 2 for x in delta[3::4]), 'unexpected AF translation')
        result.append(tuple(delta))
    check(at==len(data), 'unexpected AF suffix')
    return result


def decode(rig, clip):
    check(80 <= len(rig) <= LIMIT, 'RIG size')
    version, size, header, _, table = struct.unpack_from('<5I', rig)
    coarse, fine, n, animated = struct.unpack_from('<ffHH', rig, 48)
    check(version==5 and header==80 and size==len(rig) and table==header+n*96
          and 0 < animated <= n <= 512 and table+314 <= size and 0 < fine < coarse < 1,
          'unsupported RIG layout')
    names = []
    for i in range(animated):
        string, parent = struct.unpack_from('<Qi',rig,header+96*i+48)
        check((i==0 and parent==-1) or 0 <= parent < i, 'invalid RIG parent')
        end = rig.find(b'\0',string,string+128)
        check(table+314 <= string < end, 'invalid RIG name offset')
        name = rig[string:end].decode('ascii')
        check(re.fullmatch('[0-9a-zA-Z_ ]+',name) and name not in names, 'invalid RIG name')
        names.append(name)
    check(names[0]=='Root' and {'C_Hips','C_Head','R_Wrist','L_Wrist'} <= set(names), 'not a human RIG')
    transforms = tracks(clip,animated,coarse,fine)
    # Ignore root motion; the ACHR owns world placement. Untracked twist
    # helpers follow their NIF parents rather than being driven a second time.
    return {name:delta for name,delta in zip(names[1:],transforms[1:]) if delta!=IDENTITY}


def prepare(actors, freeze):
    rigs = sorted({a['skeleton'] for a in actors if a.get('skeleton') in CLIPS})
    poses = {}
    for skeleton in rigs:
        path, clip = skeleton[:-3]+'rig', CLIPS[skeleton]
        try:
            root = freeze([path,clip])
            check(root is not None,'missing idle source')
            def load(logical):
                with (root/logical).open('rb') as stream:
                    return stream.read(LIMIT+1)
            raw, animation = load(path), load(clip)
            poses[skeleton] = decode(raw, animation)
            note = dict(status='actor_idle_pose', frame=0, clip=clip, rig=path,
                        driven=len(poses[skeleton]), rig_sha256=hashlib.sha256(raw).hexdigest(),
                        clip_sha256=hashlib.sha256(animation).hexdigest())
        except (OSError,ValueError,RuntimeError) as exc:
            note = dict(status='actor_idle_pose_partial',reason='missing AF/RIG input'
                        if isinstance(exc,OSError) else str(exc)[:128])
        for actor in actors:
            if actor.get('skeleton')==skeleton:
                actor['idle'] = note.copy()
                if skeleton in poses:
                    actor['mode'] = 'actor_idle_pose_approx'
                else:
                    actor.setdefault('degradations',[]).append('actor_idle_pose_partial')
    return poses
