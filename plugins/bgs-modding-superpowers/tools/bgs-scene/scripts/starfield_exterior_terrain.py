"""Resolve a live Starfield WRLD's authored overlay and build pinned BTD terrain inputs."""
import json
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
                          encoding='utf-8', errors='replace', timeout=60)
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


def build(pipe, file, form, file_for_id, btd_exe, diagnostic, root, out, grid, freeze):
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
    for y in range(ty0, ty1 + 1):
        for x in range(tx0, tx1 + 1):
            data = inspect(btd_exe, 'inspect-btd-surface-cell', '--root', root, '--input',
                           logical, '--x', x, '--y', y)
            docs[x, y] = data
            ltex = data['ltex_form_ids']
            ids.add(ltex[0])
            used = {code & 7 for code in data['surface_codes'] if code >> 3}
            ids.update(ltex[i] for i in used if i < len(ltex))
    order = sorted(ids)
    if len(order) > 8:
        raise ValueError("The BTD compatibility projection supports 8 material slots")
    textures = [texture_for_ltex(pipe, file_for_id, diagnostic, root / CDB, value) for value in order]
    freeze(textures)
    slots = {value: i for i, value in enumerate(order)}
    index = bytearray(width * height * 4)
    unresolved = 0
    for (x, y), data in docs.items():
        tile, missing = BTD.surface_texels(data['ltex_form_ids'], data['surface_codes'], slots)
        unresolved += missing
        for row in range(samples):
            dst = ((y - ty0) * samples + row) * width * 4 + (x - tx0) * samples * 4
            start = row * samples * 4
            index[dst:dst + samples * 4] = tile[start:start + samples * 4]
    mesh, heights = out / 'terrain_mesh.bin', out / 'terrain_heights.bin'
    full_heights, _, _ = BTD.terrain_height_samples(btd_exe, root, logical, grid=(tx0,ty0,tx1,ty1))
    heights.write_bytes(struct.pack("<%df" % len(full_heights), *full_heights))
    near = ((x0-tx0)*samples, (y0-ty0)*samples,
            min(width-1,(x1-tx0+1)*samples), min(height-1,(y1-ty0+1)*samples))
    origin = (tx0 * BTD.BTD_CELL_UNITS, ty0 * BTD.BTD_CELL_UNITS)
    step = BTD.BTD_CELL_UNITS / samples
    blob, near_tris, ring_tris = BTD.adaptive_btd_mesh(full_heights, width, height, near,
                                                       origin=origin, step=step)
    mesh.write_bytes(blob)
    index_path, weight = out / 'terrain_index.bin', out / 'terrain_weight.bin'
    index_path.write_bytes(index)
    weight.write_bytes(index[2::4])
    pin = BTD.pin
    terrain = {'source': 'btd_surface', 'mesh': pin(mesh), 'heights': pin(heights),
               'index': pin(index_path), 'weight': pin(weight),
               'materials': [pin(root / texture) for texture in textures],
               'far_field': 'procedural_backdrop',
               'grid': {'width': width, 'height': height, 'cells': len(docs),
                        'originX': origin[0], 'originY': origin[1],
                        'sampleStep': step, 'tiling': 10.0},
               'ring_triangles': ring_tris}
    cx = min(width-1, (near[0]+near[2])//2)
    cy = min(height-1, (near[1]+near[3])//2)
    return terrain, {'logical': logical, 'cells': len(docs), 'triangles': near_tris+ring_tris,
                     'nearTriangles': near_tris, 'ringTriangles': ring_tris,
                     'nearCenterHeight': full_heights[cy*width+cx], 'far_field': 'procedural_backdrop',
                     'pages': len(textures), 'authoredCellShape': [nx,ny], 'outOfTableSamples': unresolved,
                     'elapsed_s': round(time.monotonic() - started, 2)}
