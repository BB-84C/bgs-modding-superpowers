"""Bounded fixed-world map inputs from a live xEdit placement snapshot, not a planet generator."""
from collections import Counter
import hashlib
import json
import math
import os
from pathlib import Path
import re
import tempfile

SCHEMA = 'xedit-world-placements/v1'
MAX_SNAPSHOT_BYTES = 512 * 1024 * 1024
# Fine materials have a separate budget from map visibility. Every placement
# still receives its own transform; identical models share a single geometry.
MAX_NATIVE_REFERENCES = 128
MAX_LARGE_REFERENCES = 16384


def overlap(records, assets):
    """Run one independent asset stage beside the pipe owner. Join before cleanup."""
    from concurrent.futures import ThreadPoolExecutor
    with ThreadPoolExecutor(max_workers=1) as pool:
        pending = pool.submit(assets)
        return records(), pending.result()


def map_camera(bounds, width=1280, height=720):
    x0, y0, x1, y1 = bounds
    cx, cz = (x0+x1+1)*50, -(y0+y1+1)*50
    span = 1.04*100*max(y1-y0+1, (x1-x0+1)*height/width)
    return dict(eye=[cx,max(2000,2*span),cz], look_at=[cx,0,cz], up=[0,0,-1], span=span)


def _check(condition, message):
    if not condition:
        raise ValueError('Starfield overview: ' + message)


def read_snapshot(directory, receipt, file, worldspace):
    """Validate a whole-world v1 export and read every CELL, including repeated XYs."""
    path = Path(receipt['path'])
    _check(receipt.get('schema') == SCHEMA and path.is_absolute() and path.parent == directory
           and re.fullmatch(r'placements-[0-9A-Fa-f-]{36}\.ndjson', path.name)
           and path.resolve() == path and path.is_file(), 'unexpected export path or schema')
    _check(0 < receipt['bytes'] <= MAX_SNAPSHOT_BYTES and path.stat().st_size == receipt['bytes'],
           'incorrect snapshot length')
    with path.open('rb') as stream:
        _check(hashlib.file_digest(stream, 'sha256').hexdigest() == receipt['sha256'], 'snapshot SHA mismatch')
        stream.seek(0)
        header = json.loads(stream.readline())
        _check(header['type'] == 'header' and header['schema'] == SCHEMA and header.get('grid') is None
               and header['file'].casefold() == file.casefold() and header['worldspace'].upper() == worldspace.upper()
               and header['cellSize'] == 100 and header['rotationUnit'] == 'degrees', 'wrong world or units')
        start = stream.tell()
        offset = receipt['indexOffset']
        _check(type(offset) is int and start <= offset < receipt['bytes'], 'invalid index offset')
        stream.seek(offset)
        index = json.loads(stream.readline())
        end = json.loads(stream.readline())
        _check(index['type'] == 'index' and end['type'] == 'end' and not stream.read(1)
               and end['indexOffset'] == offset and end['cells'] == len(index['cells']) == receipt['cells']
               and index['rnamCount'] == receipt['rnam'] and index['extraCount'] == receipt['extra']
               and index['rnamOffset']+index['rnamLength'] == offset, 'invalid index or footer')
        stream.seek(start)
        segments = Counter()
        persistent, placements, entries = 0, 0, {}
        for item in index['cells']:
            _check(stream.tell() == item['byteOffset'], 'noncontiguous CELL segment')
            marker = json.loads(stream.readline())
            _check(marker['type'] == 'cell' and marker['formId'] == item['formId']
                   and marker.get('grid') == item.get('grid'), 'CELL marker and index differ')
            if item['persistent']:
                persistent += 1
            elif item.get('grid') is not None and not item['deleted']:
                segments[tuple(item['grid'])] += 1
            for _ in range(item['count']):
                entry = json.loads(stream.readline())
                placements += 1
                if not item['deleted']:
                    entries[entry['formId'].upper()] = entry
            _check(stream.tell() == item['byteOffset'] + item['byteLength'], 'CELL byte count differs')
        _check(stream.tell() == index['rnamOffset'], 'invalid RNAM offset')
        coverage, extra = [], 0
        for _ in range(index['rnamCount']):
            row = json.loads(stream.readline())
            _check(row['type'] == 'rnam', 'invalid RNAM row')
            form = (row.get('ref') or {}).get('formId')
            if row.get('reference'):
                extra += 1
                entry = row['reference']
                _check(entry['formId'] == form, 'RNAM placement identity differs')
                entries[form.upper()] = entry
            winner = row.get('winner') or {}
            if form and winner and not winner.get('deleted') and not winner.get('initiallyDisabled'):
                coverage.append((form.upper(), tuple(row['coverage'])))
        _check(extra == receipt['extra'] and placements+extra == end['placements'] == receipt['placements']
               and stream.tell() == offset, 'placement or RNAM total differs')
    return entries, dict(schema=SCHEMA, sha256=receipt['sha256'], bytes=receipt['bytes'],
                         export_ms=receipt.get('elapsedMs'), editor_id=header.get('editorId'),
                         segments=receipt['cells'], grid_cells=len(segments), persistent_segments=persistent,
                         placements=receipt['placements'], rnam_rows=receipt['rnam'], coverage=coverage,
                         cell_coords=set(segments))


def export(pipe, file, worldspace):
    caps = pipe.call('system.capabilities', {})
    _check(caps.get('result', {}).get('supports', {}).get('worldExportPlacements') is True,
           'requires xEdit world.export_placements (0.48+)')
    root = Path(os.environ.get('BGS_XEDIT_EXPORT_ROOT', ''))
    _check(root.is_absolute() and root != Path(root.anchor) and root.is_dir() and root.resolve() == root,
           'configure the same existing BGS_XEDIT_EXPORT_ROOT for xEdit and scene, then restart the session')
    # Only the newly allocated leaf belongs to this operation; never sweep the shared root.
    with tempfile.TemporaryDirectory(dir=root, prefix='sf-map-') as folder:
        result = pipe.call('world.export_placements', dict(file=file,formId=worldspace,out=folder), timeout_ms=210000)
        _check(result.get('ok'), 'world.export_placements: ' + str(result.get('error'))[:400])
        return read_snapshot(Path(folder), result['result'], file, worldspace)


def select(entries, snapshot, bounds):
    """Only large, winning static placements covering the authored terrain reach the exporter."""
    x0,y0,x1,y1 = bounds
    def inside(cell):
        x,y = cell
        return x0 <= x <= x1 and y0 <= y <= y1
    coverage = Counter(form for form, cell in snapshot['coverage'] if inside(cell))
    present = set()
    selected = []
    for form, entry in entries.items():
        pos = entry.get('position') or {}
        if (entry.get('deleted') or entry.get('initiallyDisabled') or not pos.get('present')
                or abs(pos['z']) > 5000):
            continue
        cell = (math.floor(pos['x']/100), math.floor(pos['y']/100))
        if inside(cell):
            present.add(cell)
        base = entry.get('base') or {}
        if (form in coverage and entry.get('signature') == 'REFR' and
                (base.get('modelLogical') or base.get('model'))):
            selected.append(entry)
    selected.sort(key=lambda item:(-coverage[item['formId'].upper()], item['formId']))
    count = len(selected)
    selected = selected[:MAX_LARGE_REFERENCES]
    metadata = {k:v for k,v in snapshot.items() if k not in ('coverage','cell_coords')}
    metadata.update(authored_cells=(x1-x0+1)*(y1-y0+1), cell_bounds=list(bounds), render_cell_bounds=list(bounds),
                    indexed_cells_in_bounds=sum(inside(c) for c in snapshot['cell_coords']), placement_cells=len(present),
                    rnam_coverages=sum(coverage.values()), rnam_unique=len(coverage), large_models=count,
                    selected_large=len(selected), omitted_by_budget=count-len(selected),
                    representation='BTDB fixed-world terrain, composite LOD and bounded large references',
                    outside_authored_bounds='preview-edge-extension')
    return selected, metadata


def _bounds_geometry(bounds):
    x,y,z,dx,dy,dz = bounds
    # Shipped BSGeometry can use six FLT_MAX values for an unset bound. It
    # isn't a world-sized box. Preserve compatible siblings and actual meshes.
    if not all(math.isfinite(v) and abs(v)<=1e5 for v in bounds) or min(dx,dy,dz)<0:
        return [], []
    if sum(v>0 for v in (dx,dy,dz)) < 2:
        return [], []
    corners = [(x+sx*dx, y+sy*dy, z+sz*dz) for sz in (-1,1) for sy in (-1,1) for sx in (-1,1)]
    return corners, [0,2,1,1,2,3, 4,5,6,5,7,6, 0,1,4,4,1,5, 2,6,3,3,6,7, 0,4,2,2,4,6, 1,3,5,5,3,7]


def model_proxy(shapes):
    """Merge native low-LOD leaves under their NIF root once, in native axes."""
    import struct
    vertices, indices = bytearray(), []
    lod_faces = bound_faces = 0
    # A per-model cap protects the renderer from pathological asset graphs.
    # Use the largest footprint first, independent of NIF traversal order.
    def area(shape):
        if any(abs(v)>1e5 for v in shape['bounds']):
            return 0.0
        x,y,z = shape['bounds'][3:]
        return x*y + y*z + x*z
    for shape in sorted(shapes,key=area,reverse=True):
        m = shape['matrix']
        points, triangles = shape.get('positions'), shape.get('indices')
        if not points or not triangles or len(triangles)+len(indices)>3*8192:
            # Do not add a giant featureless envelope over valid low-LOD detail.
            # If an authored slot exists on this model, favour it over bound leaves.
            continue
        if len(triangles)%3 or any(not 0 <= i < len(points) for i in triangles):
            raise ValueError('invalid overview indices')
        base = len(vertices)//12
        if base + len(points)>65535:
            continue
        for point in points:
            v = [sum(m[4*i+j]*point[j] for j in range(3)) + m[4*i+3] for i in range(3)]
            if not all(math.isfinite(x) and abs(x)<=1e5 for x in v):
                raise ValueError('invalid overview position')
            vertices.extend(struct.pack('<3f',*v))
        indices.extend(base+i for i in triangles)
        lod_faces += len(triangles)//3
    if not indices:
        for shape in sorted(shapes,key=area,reverse=True)[:8]:
            points, triangles = _bounds_geometry(shape['bounds'])
            m = shape['matrix']
            base = len(vertices)//12
            for point in points:
                v = [sum(m[4*i+j]*point[j] for j in range(3)) + m[4*i+3] for i in range(3)]
                if not all(math.isfinite(x) and abs(x)<=1e5 for x in v):
                    raise ValueError('invalid overview bound')
                vertices.extend(struct.pack('<3f',*v))
            indices.extend(base+i for i in triangles)
            bound_faces += len(triangles)//3
    if not indices:
        return None
    return dict(vertices=len(vertices)//12, faces=len(indices)//3, lod_faces=lod_faces,
                bound_faces=bound_faces, blob=bytes(vertices)+struct.pack('<%dI'%len(indices),*indices))


def _inspect_models(exe, root, names):
    import subprocess
    command = [str(exe), 'inspect-diagnostic-scene', '--game','starfield','--root',str(root),
               '--overview-proxy','--json']
    for i, name in enumerate(names):
        model = 'm%d'%i
        command.extend(['--model',model,name,'0','--place','p%d'%i,model,'0','0','0','0','0','0','1'])
    reply=subprocess.run(command,capture_output=True,timeout=90,
                         creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
    if not reply.stdout or len(reply.stdout)>32*1024*1024:
        raise ValueError('invalid map model inspection size')
    doc=json.loads(reply.stdout)
    _check(doc.get('ok') and doc['data'].get('schema')=='bgs-scene-map-models/v1',
           'requires a matching --overview-proxy diagnostic: '+str(doc.get('error'))[:280])
    models=doc['data']['models']
    _check([m['id'] for m in models]==['m%d'%i for i in range(len(names))], 'model order differs')
    return dict(zip(names,models))


def proxies(root, out, diagnostic, freeze, instances, cache):
    """Build a pinned model pool. A normal package wins per-instance at mount time."""
    import base64
    from concurrent.futures import ThreadPoolExecutor
    import time
    import starfield_cache as SFC
    import bgs_scene_worker as W
    start=time.monotonic()
    names=sorted({item['logical'] for item in instances})
    freeze(names)
    revision=SFC.digest(SFC.file_hash(diagnostic),SFC.file_hash(__file__)) if cache else None
    found, missing, candidates, dependencies, blocked = {}, [], {}, set(), {}
    for name in names:
        if not (root/name).is_file():
            blocked[name]='missing_nif'
            continue
        if cache:
            key=SFC.digest(revision,name,SFC.file_hash(root/name))
            candidates[name]=cache/'map-meshes'/key
            stored=SFC.read(candidates[name])
            if stored:
                freeze(stored['dependencies'].keys())
                if all((root/p).is_file() and SFC.file_hash(root/p)==sha for p,sha in stored['dependencies'].items()):
                    found[name]=dict(stored['model'],blob=base64.b64decode(stored['model']['blob'],validate=True))
                    continue
        missing.append(name)
    cache_hits=len(found)
    # The native response caps its aggregate face count. Group at most three
    # models so one large NIF cannot consume the neighbouring model's budget.
    batches=[missing[i:i+3] for i in range(0,len(missing),3)]
    def inspect(group):
        return _inspect_models(diagnostic,root,group)
    with ThreadPoolExecutor(max_workers=3) as pool:
        for group in pool.map(inspect,batches):
            for model in group.values():
                dependencies.update(s['mesh'] for s in model.get('shapes',[]) if s.get('mesh'))
        freeze(sorted(dependencies))
        for group in pool.map(inspect,batches):
            for name,doc in group.items():
                shapes=doc.get('shapes',[])
                obj=model_proxy(shapes)
                if not obj:
                    blocked[name]=doc.get('error','no_geometry')
                    continue
                found[name]=obj
                paths={s['mesh'] for s in shapes if 'mesh' in s}
                if cache and all((root/p).is_file() for p in paths):
                    stored=dict(obj,blob=base64.b64encode(obj['blob']).decode('ascii'))
                    SFC.publish(candidates[name],dict(model=stored,dependencies={p:SFC.file_hash(root/p) for p in paths}))
    blob=bytearray()
    models={}
    for name,obj in found.items():
        data=obj.pop('blob')
        _check(len(blob)+len(data)<=64*1024*1024,'proxy geometry exceeds 64 MiB')
        models[name]=dict(obj,offset=len(blob))
        blob.extend(data)
    path=out/'map-models.bin'
    path.write_bytes(blob)
    rows=[dict(id=item['refr'].lower(),model=item['logical'],matrix=item['matrix']) for item in instances]
    stats=dict(models=len(models),requested=len(rows),geometry_bytes=len(blob),decoded_models=len(missing),
               cache_hits=cache_hits,unavailable=len(blocked),examples=list(blocked.items())[:8],
               build_s=round(time.monotonic()-start,3))
    pin = W.write_new_json(out/'map-models.json',dict(schema='bgs-scene-map-models/v1',stats=stats,
                                                    geometry=W.pin(path) if blob else None,models=models,rows=rows))
    return pin, native_candidates(instances,models)


def native_candidates(instances, models):
    """Spend material budget on landmarks and shapes with no usable coarse slot.

    A bounds proxy is only the last safety net for an unavailable native export,
    never a substitute for a terrain slab with real geometry in the archives.
    """
    # A repeated model does not require another material or mesh decode. Avoid
    # changing its appearance according to the order of individual references.
    full = {item['logical'] for item in instances[:MAX_NATIVE_REFERENCES]}
    return [row for row in instances if row['logical'] in full or
            not models.get(row['logical'],{}).get('lod_faces')]
