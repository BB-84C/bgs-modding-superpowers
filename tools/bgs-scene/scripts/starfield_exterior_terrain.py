"""Resolve a live Starfield WRLD's authored overlay and build pinned BTD terrain inputs."""
from concurrent.futures import ThreadPoolExecutor
import json
import starfield_cache as SFC
import re
import struct
import subprocess
import time

import starfield_exterior_view as BTD

CDB = 'materials/materialsbeta.cdb'


def call(pipe, command, args):
    reply = pipe.call(command, args)
    if not reply.get('ok'):
        raise ValueError('%s: %s' % (command, reply.get('error')))
    return reply['result']


def winning(pipe, file, form_id):
    found = call(pipe, 'records.winning_override', {'file': file, 'formId': form_id})
    location = found['locator']
    return {'file': location['file'], 'formId': location['formId']}


def children(pipe, loc, path=''):
    return call(pipe, 'elements.children', {**loc, 'path': path}).get('children', [])


def overlay_path(pipe, file, form_id, file_for_id):
    wrld = winning(pipe, file, form_id)
    # The WRLD's Surface Block is the BNAM inside Worldspace Overlay, not the root Biome BNAM.
    frontier = [(item, 0) for item in children(pipe, wrld)
                if item['object'].get('name') == 'Base Form Components']
    blocks = set()
    while frontier:
        entry, depth = frontier.pop()
        obj = entry['object']
        match = re.search(r'\[SFBK:([0-9A-Fa-f]{8})\]', obj.get('value') or obj.get('summary') or '')
        if obj.get('name') == 'BNAM - Surface Block' and match:
            blocks.add(match[1].upper())
        elif depth < 4 and 'children' in entry.get('relations', {}):
            frontier.extend((item, depth + 1) for item in children(pipe, wrld, entry['locator']['path']))
    if len(blocks) != 1:
        raise ValueError('Expected exactly one authored WRLD Surface Block, found %s' % sorted(blocks))
    block = next(iter(blocks))
    loc = winning(pipe, file_for_id(block), block)
    path = subrecord(pipe, loc, 'ANAM').replace('\\', '/').lower().removeprefix('data/')
    if not re.fullmatch(r'terrain/(?:[a-z0-9_ -]+/)*[a-z0-9_ -]+\.btd', path):
        raise ValueError('Unsupported SFBK Data File: %r' % path)
    return path


def subrecord(pipe, loc, signature):
    for child in children(pipe, loc):
        obj = child['object']
        if str(obj.get('name', '')).startswith(signature + ' -'):
            return str(obj.get('value') or '')
    raise ValueError('%(file)s:%(formId)s has no ' % loc + signature)


def inspect(exe, *args):
    done = subprocess.run([str(exe), *map(str, args)], capture_output=True, text=True,
                          encoding='utf-8', errors='replace', timeout=60,
                          creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
    lines = done.stdout.strip().splitlines()
    result = json.loads(lines[-1]) if lines else {}
    if not result.get('ok'):
        raise ValueError('%s: %s' % (args[0], result.get('error') or done.stderr[:300]))
    return result['data']


def texture_for_ltex(pipe, file_for_id, diagnostic, cdb, value):
    form = '%08X' % value
    loc = winning(pipe, file_for_id(form), form)
    material = subrecord(pipe, loc, 'BNAM').replace('\\', '/').removeprefix('Data/')
    evidence = inspect(diagnostic, 'inspect-material', '--game', 'starfield', '--cdb', cdb,
                       '--material', material, '--json')['inspection']
    for texture in evidence['derived'].get('textures', []):
        if texture.get('slot') == 0 and texture.get('normalized_path'):
            logical = texture['normalized_path'].replace('\\', '/').lower()
            if re.fullmatch(r'textures/(?:[a-z0-9_. -]+/)*[a-z0-9_ -]+\.dds', logical) and '..' not in logical.split('/'):
                return logical
    raise ValueError('LTEX %s has no supported colour page' % form)


def perimeter_weights(planes, width, height):
    """One linear LTEX distribution for the preview. Never sample a second interior row."""
    sums = [[0]*4 for _ in planes]
    perimeter = [y*width+x for y in (0,height-1) for x in range(width)]
    perimeter.extend(y*width+x for y in range(1,height-1) for x in (0,width-1))
    for i, plane in enumerate(planes):
        for pixel in perimeter:
            for channel in range(4):
                sums[i][channel] += plane[4*pixel+channel]
    normalizer = sum(map(sum, sums))
    if not normalizer:
        raise ValueError('BTD perimeter contains no terrain layers')
    return [[v/normalizer for v in row] for row in sums]


def build(pipe, file, form, file_for_id, btd_exe, diagnostic, root, out, grid, freeze, *, cache=None, resident=None):
    started = time.monotonic()
    x0, y0, x1, y1 = grid
    logical = overlay_path(pipe, file, form, file_for_id)
    freeze([logical, CDB])
    samples = BTD.BTD_SAMPLES
    layout = inspect(btd_exe, 'inspect-btd-layout', '--root', root, '--input', logical)
    tx0, ty0 = layout['file_cell_origin_xy']
    nx, ny = layout['cell_shape']
    tx1, ty1 = tx0 + nx - 1, ty0 + ny - 1
    if not (tx0 <= x0 <= x1 <= tx1 and ty0 <= y0 <= y1 <= ty1):
        raise ValueError(f'Grid {grid} is outside authored BTDB bounds {(tx0, ty0, tx1, ty1)}')
    width, height = layout['sample_shape']
    docs = {}
    ids = set()
    tile_revision = SFC.digest(logical,SFC.file_hash(btd_exe),SFC.file_hash(root/logical)) if cache else None
    tile_hits=0
    heights_by_cell={}
    def tile(xy):
        x,y=xy
        entry=cache/'cells'/SFC.digest(tile_revision,xy) if tile_revision else None
        stored=SFC.read(entry)
        if stored:
            return stored,True
        surface=inspect(btd_exe,'inspect-btd-surface-cell','--root',root,'--input',logical,'--x',x,'--y',y)
        height_data=inspect(btd_exe,'inspect-btd-cell','--root',root,'--input',logical,'--x',x,'--y',y)
        result=dict(surface={k:surface[k] for k in ('ltex_form_ids','quadrants','surface_codes')},
                    height={k:height_data[k] for k in ('height_codes','header_range')})
        SFC.publish(entry,result)
        return result,False
    coords=[(x,y) for y in range(ty0,ty1+1) for x in range(tx0,tx1+1)]
    with ThreadPoolExecutor(max_workers=4) as pool:
        for xy,(tile_data,hit) in zip(coords,pool.map(tile,coords)):
            tile_hits+=int(hit)
            data=tile_data['surface']
            heights_by_cell[xy]=tile_data['height']
            quadrants=[BTD.btd_quadrant_layers(data['ltex_form_ids'],q['raw_bytes']) for q in data['quadrants']]
            docs[xy]=(data['surface_codes'],quadrants)
            for base,layers in quadrants:
                ids.update(form for form in (base,*layers) if form is not None)
    order = sorted(ids)
    if not order or len(order) > BTD.BTD_PALETTE_LIMIT:
        raise ValueError(f"BTD colour preview needs 1–{BTD.BTD_PALETTE_LIMIT} pages; got {len(order)}")
    textures = [texture_for_ltex(pipe, file_for_id, diagnostic, root / CDB, value) for value in order]
    freeze(textures)
    slots = {value: i for i, value in enumerate(order)}
    planes = [bytearray(width * height * 4) for _ in range((len(order)+3)//4)]
    cache = {}
    unresolved = 0
    half = samples // 2
    for (x, y), (codes, palettes) in docs.items():
        tables = [cache.setdefault(palette, {}) for palette in palettes]
        for v in range(samples):
            dest = ((y-ty0)*samples+v)*width*4 + (x-tx0)*samples*4
            for qx in range(2):
                q = (v//half)*2 + qx
                table, palette = tables[q], palettes[q]
                src = v*samples + qx*half
                for word in codes[src:src+half]:
                    # Only 15 bits are the five alpha fields.
                    word &= 0x7fff
                    entry = table.get(word)
                    if entry is None:
                        packed, bad = BTD.btd_layer_weights(word, palette, slots)
                        entry = table[word] = (tuple(packed[i:i+4] for i in range(0,len(packed),4)), bad)
                    chunks, bad = entry
                    unresolved += bad
                    for plane, chunk in zip(planes, chunks):
                        plane[dest:dest+4] = chunk
                    dest += 4
    mesh, heights = out / 'terrain_mesh.bin', out / 'terrain_heights.bin'
    full_heights, _, _ = BTD.terrain_height_samples(btd_exe, root, logical, grid=(tx0,ty0,tx1,ty1), cells=heights_by_cell)
    heights.write_bytes(struct.pack("<%df" % len(full_heights), *full_heights))
    near = ((x0-tx0)*samples, (y0-ty0)*samples,
            min(width-1,(x1-tx0+1)*samples), min(height-1,(y1-ty0+1)*samples))
    origin = (tx0 * BTD.BTD_CELL_UNITS, ty0 * BTD.BTD_CELL_UNITS)
    step = BTD.BTD_CELL_UNITS / samples
    # Each parent is still a 128² tile, covering 2, 4 or 8 whole cells. The last
    # tile can be partial; never display directory padding outside the file shape.
    parents, bands, fallback = {}, [], []
    def coarse(level, x, y):
        scale = 1 << level
        span = samples*scale
        tile_x, tile_y = x//span, y//span
        key = (level,tile_x,tile_y)
        if key not in parents:
            try:
                data = inspect(btd_exe, 'inspect-btd-cell', '--root', root, '--input', logical,
                               '--x', tx0+tile_x*scale, '--y', ty0+tile_y*scale, '--lod', level)
                if (data.get('sample_origin_xy') != [tile_x*span,tile_y*span]
                        or data.get('sample_stride') != scale or len(data['height_codes']) != samples**2):
                    raise ValueError('unexpected BTDB parent lattice')
                parents[key] = data['height_codes']
            except (ValueError,KeyError) as error:
                # Older CLI or damaged parent: the already validated LOD0 still covers this tile.
                parents[key] = None
                fallback.append(dict(tile=key, reason=str(error)[:160]))
        codes = parents[key]
        if codes is None:
            return full_heights[y*width+x]
        lo,hi = layout['header_range']
        return lo + (hi-lo)*codes[(y%span//scale)*samples + x%span//scale]/65535.
    blob, near_tris, ring_tris = BTD.adaptive_btd_mesh(full_heights, width, height, near,
            origin=origin, step=step, parent=coarse, horizon=128*samples, bands=bands)
    ring = dict(levels=bands, parentTiles=sum(v is not None for v in parents.values()),
                lod0Fallbacks=fallback, extension_m=128*BTD.BTD_CELL_UNITS,
                preview_source='perimeter-mean-variance-and-ltex-mixture', height_transition_m=230,
                paint_transition_nominal_m=170, colour_transition_m=120)
    mesh.write_bytes(blob)
    if resident is not None:
        # Keep the CPU height planes and native parent sampler, not the xEdit pipe,
        # archive index, decoded LTEX pages or the generated vertex buffers.
        def centered(cell):
            x, y = cell
            if not (tx0 <= x <= tx1 and ty0 <= y <= ty1):
                raise ValueError('camera cell outside authored BTDB bounds')
            left, bottom = (x-tx0)*samples, (y-ty0)*samples
            footprint = (left, bottom, min(width-1,left+samples), min(height-1,bottom+samples))
            layers = []
            raw, near_count, ring_count = BTD.adaptive_btd_mesh(full_heights, width, height, footprint,
                origin=origin, step=step, parent=coarse, horizon=128*samples, bands=layers)
            return raw, dict(center=list(cell), near=list(footprint), near_triangles=near_count,
                             ring_triangles=ring_count, levels=layers, lod0Fallbacks=list(fallback))
        resident['centered'] = centered
    pin = BTD.pin
    weights = []
    for i, plane in enumerate(planes):
        path = out / ('terrain_weights_%d.bin' % i)
        path.write_bytes(plane)
        weights.append(pin(path))
    terrain = {'source': 'btd_surface', 'mesh': pin(mesh), 'heights': pin(heights),
               'weight_pages': weights, 'perimeter_weights': perimeter_weights(planes,width,height),
               'materials': [pin(root / texture) for texture in textures],
               'far_field': 'btd_lod_and_preview_horizon', 'btd_ring': ring,
               'grid': {'width': width, 'height': height, 'cells': len(docs),
                        'originX': origin[0], 'originY': origin[1],
                        'sampleStep': step, 'tiling': 10.0},
               'ring_triangles': ring_tris}
    cx = min(width-1, (near[0]+near[2])//2)
    cy = min(height-1, (near[1]+near[3])//2)
    return terrain, {'logical': logical, 'cells': len(docs), 'triangles': near_tris+ring_tris,
                     'nearTriangles': near_tris, 'ringTriangles': ring_tris,
                     'nearCenterHeight': full_heights[cy*width+cx], 'far_field': 'btd_lod_and_preview_horizon', 'btd_ring': ring,
                     'pages': len(textures), 'surfaceProjection': 'quadrant-five-alpha-preview',
                      'materialFormIds': ['%08X' % f for f in order], 'authoredCellShape': [nx,ny],
                      'authoredCellGrid': [tx0,ty0,tx1,ty1], 'outOfTableSamples': unresolved,
                     'tileCacheHits':tile_hits, 'elapsed_s': round(time.monotonic() - started, 2)}
