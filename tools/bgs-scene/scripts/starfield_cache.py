"""Derived Starfield data below the caller's leased stock archive revision.

Cache source data, never frames. Every restored native package is temporary and
passes through the normal SHA acknowledgement/eviction mailbox. Texture payloads
are slices of source DDS files and do not occupy a second permanent cache.
"""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import tempfile


def digest(*parts):
    return hashlib.sha256(json.dumps(parts, sort_keys=True, separators=(',', ':')).encode()).hexdigest()


def file_hash(path):
    with Path(path).open('rb') as f:
        return hashlib.file_digest(f,'sha256').hexdigest()


def _logical(root, name):
    """Resolve a stock member name without allowing it to leave the Data root.

    Authored asset names are not restricted to a tidy character class: Starfield
    ships names with punctuation the classic games do not use, and a whole build
    must not fail over one of them. Containment is what matters here, so only an
    absolute path or a `.`/`..`/empty segment is refused.
    """
    text = str(name).replace('\\', '/')
    if not text or text.startswith('/') or re.match(r'^[a-zA-Z]:', text) or any(
            part in ('', '.', '..') for part in text.split('/')):
        raise ValueError('Invalid stock cache member: %r' % (name,))
    return root / text


def loose_stamp(data, names):
    existing = []
    for name in sorted(names):
        path = _logical(data,name)
        if path.is_file():
            existing.append((name,file_hash(path)))
    return digest(existing)


def record_stamp(args, files, winner):
    """No in-memory generation exists. Never cache an editable or dirty roster."""
    if not args.frozen_members or not files or not winner.get('file'):
        return None
    stamps = []
    try:
        for plugin in files:
            if plugin.get('modified') is not False or plugin.get('isEditable') is not False:
                return None
            path = _logical(args.data_dir,plugin['name'])
            stat = path.stat()
            stamps.append((plugin,stat.st_size,stat.st_mtime_ns,stat.st_ino))
    except (KeyError,OSError,ValueError):
        return None
    # Bind to the daemon snapshot as well as every plugin revision: a changed
    # on-disk file is not proof that a live daemon has reloaded it.
    return digest(args.xedit_pid,args.file,args.worldspace,winner,stamps)


def read(entry):
    if not entry:
        return None
    try:
        marker=entry/'complete.json'
        if marker.is_symlink() or marker.stat().st_size > 64*1024**2:
            return None
        obj=json.loads(marker.read_bytes())
        if obj['key']==entry.name and digest(obj['data'])==obj['sha256']:
            from bgs_scene_worker import touch_cache_entry
            touch_cache_entry(marker)
            return obj['data']
    except (OSError,KeyError,TypeError,ValueError):
        pass
    return None


def publish(entry, data, populate=None):
    if not entry or entry.exists():
        return
    entry.parent.mkdir(exist_ok=True,parents=True)
    temp=Path(tempfile.mkdtemp(prefix='.sf-stage-',dir=entry.parent))
    try:
        if populate:
            populate(temp)
        (temp/'complete.json').write_text(json.dumps(dict(key=entry.name,data=data,sha256=digest(data))),encoding='utf-8')
        temp.rename(entry)
    except (OSError,ValueError):
        # Caching is optional. Never lose a good publication on a cache failure.
        pass
    finally:
        if temp.exists():
            shutil.rmtree(temp)


def terrain(entry, build, root, out, freeze):
    """Rebind the cached BTD tile group to this session, never old absolute paths."""
    import time
    import starfield_exterior_view as BTD
    started=time.monotonic()
    marker=read(entry)
    if marker:
        try:
            spec, stats = marker['spec'], marker['stats']
            freeze([stats['logical'],'materials/materialsbeta.cdb',*marker['materials']])
            for row in (spec['mesh'],spec['heights'],*spec['weight_pages']):
                source=_logical(entry,row['path'])
                if file_hash(source)!=row['sha256']:
                    raise ValueError('cached terrain fingerprint mismatch')
                row['path']=str(source)
            spec['materials']=[BTD.pin(_logical(root,n)) for n in marker['materials']]
            return spec,dict(stats,elapsed_s=round(time.monotonic()-started,3),cacheHit=True)
        except (KeyError,TypeError,OSError,ValueError):
            pass
    spec,stats=build()
    if entry:
        stored=json.loads(json.dumps(spec))
        mats=[str(Path(p['path']).relative_to(root).as_posix()) for p in stored.pop('materials')]
        def save(temp):
            for row in (stored['mesh'],stored['heights'],*stored['weight_pages']):
                p=Path(row['path'])
                os.link(p,temp/p.name)
                row['path']=p.name
        publish(entry,dict(spec=stored,stats=stats,materials=mats),save)
    return spec,dict(stats,cacheHit=False)


def save_part(entry, package, info, carry):
    if not entry or entry.exists():
        return
    meta = {'info':info, 'carry':carry}
    def store(temp):
        manifest=(package/'scene.json').read_bytes()
        meta['sceneSha']=hashlib.sha256(manifest).hexdigest()
        (temp/'scene.json').write_bytes(manifest)
        with (temp/'geometry.bin').open('wb') as dst:
            for row in json.loads(manifest)['files']:
                if row['path'].startswith('geometry/'):
                    with _logical(package,row['path']).open('rb') as f:
                        shutil.copyfileobj(f,dst,1024*1024)
    publish(entry,meta,store)


def load_part(entry, root, package):
    meta=read(entry)
    if not meta or package.exists():
        return None
    try:
        manifest=(entry/'scene.json').read_bytes()
        if hashlib.sha256(manifest).hexdigest()!=meta['sceneSha']:
            return None
        scene=json.loads(manifest)
        sources={s['source_id']:s['logical_path'] for s in scene['sources']}
        textures={t['file_id']:t for t in scene['textures']}
        package.mkdir()
        (package/'geometry').mkdir();(package/'textures').mkdir()
        with (entry/'geometry.bin').open('rb') as packed:
            for row in scene['files']:
                size=row['bytes']
                if not 0 < size <= 268435456:
                    raise ValueError('invalid cached stream size')
                if row['path'].startswith('geometry/'):
                    data=packed.read(size)
                else:
                    texture=textures[row['file_id']]
                    with _logical(root,sources[texture['source_id']]).open('rb') as f:
                        data=bytearray()
                        for mip in texture['mips']:
                            if not 0 < mip['bytes'] <= size-len(data):
                                raise ValueError('invalid mip in cached scene')
                            f.seek(mip['source_offset_bytes'])
                            data.extend(f.read(mip['bytes']))
                if len(data)!=size or hashlib.sha256(data).hexdigest()!=row['sha256']:
                    raise ValueError('cache payload mismatch')
                _logical(package,row['path']).write_bytes(data)
        (package/'scene.json').write_bytes(manifest)
        return meta['info'],meta['carry']
    except (KeyError,TypeError,ValueError,OSError):
        shutil.rmtree(package,ignore_errors=True)
        return None
