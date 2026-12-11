"""Build the native exterior water layer from read-only xEdit records, not terrain guesses."""
import math
import re
import struct

SCHEMA = 'bgs-scene-water-planes/v1'
CELL_BU = 4096
ALLOWED_ABS_BU = 1_000_000


def read_height(reply):
    details = reply.get('valueDetails') or {}
    bits = str(details.get('bitsHex') or '').upper()
    if bits == '7F7FFFFF':
        return None, 'default'
    if bits == 'FF7FFFFF':
        return None, 'sentinel'
    if re.fullmatch('[0-9A-F]{8}', bits):
        value = struct.unpack('>f', bytes.fromhex(bits))[0]
        if math.isfinite(value) and abs(value) <= ALLOWED_ABS_BU:
            return value, 'explicit'
        return None, 'invalid'
    return None, 'invalid' if reply else 'absent'


def effective_height(flags, reply, default):
    if flags is None:
        return None, 'flags_unavailable'
    if 'Has Water' not in flags.split(', '):
        return None, 'dry'
    height, state = read_height(reply)
    if state == 'explicit':
        return height, 'CELL.XCLW'
    if state in ('default', 'absent') and default is not None:
        return default, 'WRLD.DNAM'
    return None, 'height_unavailable'


def border_cells(lo, hi):
    x0, y0 = lo
    x1, y1 = hi
    return ({(x,y) for x in (x0-1,x1+1) for y in range(y0-1,y1+2)}
            | {(x,y) for x in range(x0,x1+1) for y in (y0-1,y1+1)})


def _get(pipe, command, args, optional=False):
    reply = pipe.call(command, args)
    if reply.get('ok'):
        return reply.get('result') or {}
    error = reply.get('error') or {}
    if optional and error.get('code') in ('not_found', 'element_not_found', 'path_not_found'):
        return {}
    raise ValueError(f'{command} water read {args}: {error}')


def _winner(pipe, locator):
    return _get(pipe, 'records.winning_override', locator)['locator']


def _record_fields(pipe, locator):
    reply = _get(pipe, 'elements.children', {**locator, 'limit': 64})
    if reply.get('truncated'):
        raise ValueError(f'incomplete water record fields: {locator}')
    return [row.get('object', {}) for row in reply.get('children', [])]


def _field(fields, name):
    return next((row for row in fields if row.get('name', '').split(' - ',1)[0] == name), {})


def _element(pipe, locator, path):
    return _get(pipe, 'elements.get', {**locator, 'path': path, 'includeValueDetails': True}, optional=True)


def _plane_height(metadata, *, lod=False, prefer_world_lod=True):
    if metadata.get('has') is not True:
        return None, 'dry_or_unknown'
    if lod:
        if metadata.get('noLodWater') is True:
            return None, 'no_lod_water'
        value = (metadata.get('lodHeight') or {}).get('value') if prefer_world_lod else None
        if type(value) in (int,float) and math.isfinite(value) and abs(value) <= ALLOWED_ABS_BU:
            return value, 'WRLD.NAM4'
    local = metadata.get('height') or {}
    if local.get('state') == 'explicit':
        value, reason = local.get('value'), 'CELL.XCLW'
    elif local.get('state') in ('missing', 'sentinel'):
        value = (metadata.get('worldDefault') or {}).get('height')
        reason = 'WRLD.DNAM'
    else:
        return None, 'height_unavailable'
    if type(value) in (int, float) and math.isfinite(value) and abs(value) <= ALLOWED_ABS_BU:
        return value, reason
    return None, 'height_unavailable'



def watr_material(game, colors, physical, record):
    fields = {x['name']: x for x in (*record, *physical, *colors) if 'name' in x}

    def rgb(name):
        match = re.fullmatch(r'RGB\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\)', fields.get(name, {}).get('summary', ''))
        if match:
            values = list(map(int, match.groups()))
            if all(v <= 255 for v in values):
                return values
        return None

    def number(name):
        try:
            v = float(fields.get(name, {}).get('value', 'nan'))
        except (TypeError, ValueError):
            return None
        return v if math.isfinite(v) else None

    def bounded(name, top=1):
        value = number(name)
        return value/top if value is not None and 0 <= value <= top else None

    shallow, deep = rgb('Shallow Color'), rgb('Deep Color')
    if shallow is None and deep is None:
        return None
    material = dict(shallow_rgb=shallow or deep, deep_rgb=deep or shallow, reflection_rgb=rgb('Reflection Color'))
    if game == 'fallout4':
        material.update(shallow_alpha=bounded('Shallow Alpha'), deep_alpha=bounded('Deep Alpha'),
                        depth_bu=number('Depth Amount'), reflectivity=bounded('Reflectivity Amount'),
                        fresnel=bounded('Fresnel Amount'), fog_amount=bounded('Underwater Fog Amount'))
    else:
        opacity = bounded('ANAM - Opacity', 100)
        material.update(shallow_alpha=opacity, deep_alpha=opacity,
                        depth_bu=number('Fog Properties - Above Water - Fog Distance - Far Plane'),
                        reflectivity=bounded('Water Properties - Reflectivity Amount'),
                        fresnel=bounded('Water Properties - Fresnel Amount'),
                        fog_amount=bounded('Fog Properties - Above Water - Fog Amount'))
    return {key: value for key, value in material.items() if value is not None}


def _ref_id(value, signature):
    match = re.search(r'\[' + signature + r':([A-Fa-f0-9]{8})\]', str(value))
    return match.group(1).upper() if match else None


def _read_watr(pipe, game, form_id, files):
    # xEdit supplies load-order FormIDs in waterType and linked-element labels.
    if not re.fullmatch('[A-Fa-f0-9]{8}', form_id):
        return None
    prefix = form_id[:5] if form_id.startswith('FE') else form_id[:2]
    plugin = files.get(prefix)
    if not plugin:
        return None
    reply = _get(pipe, 'records.winning_override', dict(file=plugin, formId=form_id), optional=True)
    obj = reply.get('object') or {}
    if obj.get('signature') != 'WATR' or obj.get('isDeleted'):
        return None
    locator = reply['locator']
    def children(path):
        result = _get(pipe, 'elements.children', {**locator, 'path':path, 'limit':64}, optional=True)
        return [row['object'] for row in result.get('children', []) if 'object' in row]
    if game == 'fallout4':
        physical = children('DNAM\\Physical Properties')
        colors = children('DNAM\\Fog Properties') + physical
    else:
        physical = children('DNAM')
        colors = children('DNAM\\Color Properties')
    material = watr_material(game, colors, physical, _record_fields(pipe, locator))
    return None if material is None else dict(material, record=locator, editor_id=obj.get('editorId'))


def collect_water(pipe, land, extent_min, extent_max, lod, game, *, lod_extent=None):
    world = land['worldspace']
    locator = {k:world[k] for k in ('file','formId')}
    wrld = _winner(pipe, locator)
    fields = _record_fields(pipe, wrld)
    flags = _field(fields, 'DATA').get('value', '')
    modern = any('water' in c for c in land.get('cells', []))
    default = read_height(_element(pipe, wrld, 'DNAM\\Default Water Height'))[0]
    far_default = read_height(_element(pipe, wrld, 'LOD Data\\NAM4'))[0]
    near = {tuple(c['grid']): c for c in land.get('cells', []) if c.get('cell')}
    halo = {}
    if lod_extent is not None:
        if not modern:
            raise ValueError('full map water needs xEdit includeWater metadata')
        if 'No LOD Water' not in flags.split(', '):
            x0,y0,x1,y1 = lod_extent
            for y in range(y0,y1+1,8):
                for x in range(x0,x1+1,8):
                    end_x,end_y = min(x+7,x1),min(y+7,y1)
                    ext = _get(pipe, 'terrain.land_layers', dict(file=world['file'], formId=world['formId'],
                        gridMin=[x,y], gridMax=[end_x,end_y], maxCells=(end_x-x+1)*(end_y-y+1),
                        alpha='none', includeWater=True))
                    for row in ext['cells']:
                        grid = tuple(row['grid'])
                        if grid not in near and row.get('cell') and (row.get('water') or {}).get('has') is True:
                            halo[grid] = row
    elif lod and 'No LOD Water' not in flags.split(', '):
        # Query a one-cell border, not the whole ring: don't flood unmapped/dry cells at DNAM.
        x0,y0 = extent_min
        x1,y1 = extent_max
        for lo, hi in [((x0-1,y0-1),(x0-1,y1+1)), ((x1+1,y0-1),(x1+1,y1+1)),
                       ((x0,y0-1),(x1,y0-1)), ((x0,y1+1),(x1,y1+1))]:
            # The direct builder bounds the near block at 64 cells; a long thin strip can be 66.
            step = (0,1) if lo[0] == hi[0] else (1,0)
            count = abs(hi[0]-lo[0])+abs(hi[1]-lo[1])+1
            for pos in range(0, count, 64):
                end = min(count-1, pos+63)
                sub_lo = [lo[i] + step[i]*pos for i in (0,1)]
                sub_hi = [lo[i] + step[i]*end for i in (0,1)]
                ext = _get(pipe, 'terrain.land_layers', dict(file=world['file'], formId=world['formId'],
                           gridMin=sub_lo, gridMax=sub_hi, maxCells=end-pos+1, alpha='none',
                           **({'includeWater': True} if modern else {})))
                halo.update({tuple(c['grid']):c for c in ext['cells'] if c.get('cell')})
    planes, observations = [], []
    world_type = _ref_id(_field(fields, 'NAM2').get('value'), 'WATR')
    files = {str(f.get('loadOrderFileId', '')).replace(':', '').upper():f['fileName']
             for f in _get(pipe, 'files.list', {}).get('files', []) if 'fileName' in f}
    materials = {}

    for scope, mapping in (('near',near), ('lod',halo)):
        for (x,y), row in sorted(mapping.items()):
            cell = row['cell']
            metadata = row.get('water')
            if isinstance(metadata, dict):
                source = cell
                height, reason = _plane_height(metadata, lod=scope == 'lod', prefer_world_lod=game == 'fallout4')
                state = (metadata.get('height') or {}).get('state')
                cell_type = metadata.get('waterType')
            else:
                source = _winner(pipe, {k:cell[k] for k in ('file','formId')})
                data = _record_fields(pipe, source)
                flag_row = _field(data, 'DATA')
                words = flag_row.get('value','') if flag_row else None
                water = _field(data, 'XCLW')
                raw = _element(pipe, source, 'XCLW') if water and words and 'Has Water' in words.split(', ') else {}
                height, reason = effective_height(words, raw, default)
                if scope == 'lod' and words and 'No LOD Water' in words.split(', '):
                    height, reason = None, 'no_lod_water'
                state = read_height(raw)[1]
                cell_type = _ref_id(_field(data, 'XCWT').get('value'), 'WATR')
            observations.append(dict(cell=[x,y], scope=scope, record=source, height_bu=height,
                                     state=reason, xclw_state=state, land_present=row.get('landPresent', True)))
            if height is not None:
                selected = None
                for water_id in filter(None,(cell_type, world_type)):
                    if water_id not in materials:
                        materials[water_id] = _read_watr(pipe, game, water_id, files)
                    if materials[water_id] is not None:
                        selected = water_id
                        break
                observations[-1].update(water_type=selected, water_type_source=('CELL.XCWT' if selected and selected==cell_type else 'WRLD.NAM2' if selected else 'default'))
                planes.append(dict(cell=[x,y], bounds_bu=[x*CELL_BU,(x+1)*CELL_BU,y*CELL_BU,(y+1)*CELL_BU],
                                   height_bu=height, scope=scope, source=reason, material=selected))
    return dict(schema=SCHEMA, planes=planes, worldspace=wrld, game=game, default_water_bu=default,
                recorded_lod_water_bu=far_default, observations=observations,
                materials={key:value for key,value in materials.items() if value is not None})
