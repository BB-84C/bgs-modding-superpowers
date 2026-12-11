"""Resolve a live Starfield WRLD's authored overlay and build pinned BTD terrain inputs."""
import json
import re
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
    if not (-2 <= x0 <= x1 <= 2 and -2 <= y0 <= y1 <= 2):
        raise ValueError('BTDB v6 coverage is the centered 5x5 grid [-2,-2,2,2]')
    logical = overlay_path(pipe, file, form, file_for_id)
    freeze([logical, CDB])
    samples = BTD.BTD_SAMPLES
    width, height = samples * (x1 - x0 + 1), samples * (y1 - y0 + 1)
    docs = {}
    ids = set()
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            data = inspect(btd_exe, 'inspect-btd-surface-cell', '--root', root, '--input',
                           logical, '--x', x, '--y', y)
            docs[x, y] = data
            ltex = data['ltex_form_ids']
            ids.add(ltex[0])
            used = {code & 7 for code in data['surface_codes'] if code >> 3}
            ids.update(ltex[i] for i in used if i < len(ltex))
    order = sorted(ids)
    if len(order) > 7:
        raise ValueError('This BTD renderer supports 7 material pages; grid uses %d' % len(order))
    textures = [texture_for_ltex(pipe, file_for_id, diagnostic, root / CDB, value) for value in order]
    freeze(textures)
    slots = {value: i for i, value in enumerate(order)}
    index = bytearray(width * height * 4)
    unresolved = 0
    for (x, y), data in docs.items():
        tile, missing = BTD.surface_texels(data['ltex_form_ids'], data['surface_codes'], slots)
        unresolved += missing
        for row in range(samples):
            dst = ((y - y0) * samples + row) * width * 4 + (x - x0) * samples * 4
            start = row * samples * 4
            index[dst:dst + samples * 4] = tile[start:start + samples * 4]
    mesh, heights = out / 'terrain_mesh.bin', out / 'terrain_heights.bin'
    blob, _, triangles = BTD.terrain_mesh(btd_exe, root, logical, heights, grid=grid)
    mesh.write_bytes(blob)
    index_path, weight = out / 'terrain_index.bin', out / 'terrain_weight.bin'
    index_path.write_bytes(index)
    weight.write_bytes(index[2::4])
    pin = BTD.pin
    terrain = {'source': 'btd_surface', 'mesh': pin(mesh), 'heights': pin(heights),
               'index': pin(index_path), 'weight': pin(weight),
               'materials': [pin(root / texture) for texture in textures],
               'grid': {'width': width, 'height': height, 'cells': len(docs),
                        'originX': x0 * BTD.BTD_CELL_UNITS, 'originY': y0 * BTD.BTD_CELL_UNITS,
                        'sampleStep': BTD.BTD_CELL_UNITS / samples, 'tiling': 10.0}}
    return terrain, {'logical': logical, 'cells': len(docs), 'triangles': triangles,
                     'pages': len(textures), 'outOfTableSamples': unresolved,
                     'elapsed_s': round(time.monotonic() - started, 2)}
