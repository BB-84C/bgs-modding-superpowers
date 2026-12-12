"""Resolve static TES5 actor parts from the live xEdit graph, without reading plugins.

A placed NPC does not name a character NIF. FaceGen is keyed by the *base*
record's defining plugin and local ID. Worn geometry comes from race-compatible
armor addons, not the inventory/drop model on ARMO or the first-person model.
"""
import math
import re


_LINK = re.compile(r'\[([A-Z0-9_]{4}):([0-9A-Fa-f]{8})\]')


def _form(value, signature):
    match = _LINK.search(str(value or ''))
    if match and match[1] == signature and int(match[2], 16):
        return match[2].upper()
    return None


def _mesh(value):
    path = str(value or '').replace('\\', '/').strip().lower()
    if (not path.endswith('.nif') or ':' in path or any(ord(c) < 32 for c in path)
            or any(p in ('', '.', '..') for p in path.split('/'))):
        return None
    return path if path.startswith('meshes/') else 'meshes/' + path


def _number(value, fallback=1.0):
    n = float(value) if value not in (None, '') else fallback
    if not math.isfinite(n) or n <= 0:
        raise ValueError('invalid_actor_scale')
    return n


class ActorGraph:
    def __init__(self, pipe, owner):
        self.pipe, self.owner = pipe, owner
        self.records, self.elements = {}, {}

    def read(self, cmd, args, optional=False):
        reply = self.pipe.call(cmd, args)
        err = reply.get('error') or {}
        if optional and err.get('code') in ('element_not_found', 'path_not_found'):
            return {}
        if not reply.get('ok') or not isinstance(reply.get('result'), dict):
            raise ValueError('actor_read:' + cmd + ':' + str(err.get('code', 'invalid_result')))
        return reply['result']

    def winner(self, form):
        if form not in self.records:
            record = self.read('records.winning_override', {'file':self.owner(form),'formId':form})
            if record['object'].get('isDeleted') or record['locator']['formId'].upper() != form:
                raise ValueError('deleted_or_mismatched_base')
            self.records[form] = record['locator']['file']
        return self.records[form]

    def element(self, form, path, many=False):
        key = (form, path, many)
        if key not in self.elements:
            args = {'file':self.winner(form), 'formId':form, 'path':path}
            if many:
                result = self.read('elements.children', {**args, 'limit':256}, optional=True)
                if result.get('truncated'):
                    raise ValueError('actor_array_truncated:' + path)
                values = [x['object'].get('value', '') for x in result.get('children', [])]
            else:
                result = self.read('elements.get', args, optional=True)
                values = result.get('object', {}).get('value')
            self.elements[key] = values
        return self.elements[key]

    def links(self, form, path, signature):
        return [ref for v in self.element(form, path, many=True) if (ref := _form(v, signature))]

    def addon(self, addon, race, sex):
        primary = _form(self.element(addon, 'RNAM'), 'RACE')
        if primary != race and race not in self.links(addon, 'Additional Races', 'RACE'):
            return None
        path = 'Biped Model\\Female\\MOD3' if sex == 'Female' else 'Biped Model\\Male\\MOD2'
        model = _mesh(self.element(addon, path))
        flags = self.element(addon, 'BOD2\\First Person Flags') or self.element(addon, 'BODT\\First Person Flags')
        slots = sorted({int(s) for s in re.findall(r'(?:^|,\s*)(\d+)\s*[-–]', str(flags or ''))})
        if not model or not slots:
            return None
        return {'arma':addon, 'model':model, 'slots':slots}

    def parts(self, entry, info):
        base = entry['base']
        npc = str(base['formId']).upper().zfill(8)
        owner = self.owner(npc)
        if not re.fullmatch(r'[^:/\\\x00-\x1f]+\.(?:esm|esp|esl)', owner, re.I):
            raise ValueError('invalid_facegen_owner')
        local = int(npc, 16) & (0xfff if npc.startswith('FE') else 0xffffff)
        flags = self.element(npc, 'ACBS\\Flags')
        if flags is None:
            raise ValueError('missing_actor_flags')
        sex = 'Female' if 'Female' in (v.strip() for v in str(flags).split(',')) else 'Male'
        race = _form(self.element(npc, 'RNAM'), 'RACE')
        if not race:
            raise ValueError('missing_actor_race')
        scale = (_number(entry.get('scale')) * _number(self.element(npc, 'NAM6'))
                 * _number(self.element(race, 'DATA\\' + sex + ' Height')))
        skin = _form(self.element(npc, 'WNAM'), 'ARMO') or _form(self.element(race, 'WNAM'), 'ARMO')
        outfit = _form(self.element(npc, 'DOFT'), 'OTFT')
        info.update(npc=npc, defining_plugin=owner, race=race, sex=sex, scale=scale,
                    outfit=outfit, skin=skin, mode='actor_bind_pose_approx')
        parts = [{'part':'facegen', 'model':f'meshes/actors/character/facegendata/facegeom/{owner.lower()}/{local:08x}.nif'}]
        gear = self.links(outfit, 'INAM', 'ARMO') if outfit else []
        covered = set()
        for kind, armors in [('outfit',gear), ('skin',[skin] if skin else [])]:
            for armor in armors:
                for addon in self.links(armor, 'Armature', 'ARMA'):
                    item = self.addon(addon, race, sex)
                    if not item or (kind == 'skin' and covered.intersection(item['slots'])):
                        continue
                    if kind == 'outfit':
                        covered.update(item['slots'])
                    parts.append({'part':kind,'armo':armor,**item})
        return parts


def expand(pipe, owner, references):
    graph = ActorGraph(pipe, owner)
    rows, actors = [], []
    for ref in references:
        base = ref.get('base') or {}
        if (ref.get('signature') != 'ACHR' or base.get('signature') != 'NPC_'
                or ref.get('deleted') or ref.get('initiallyDisabled')):
            continue
        form = str(ref.get('formId', '')).upper().zfill(8)
        info = {'achr':form, 'editor_id':base.get('editorId'), 'parts':[]}
        actors.append(info)
        try:
            if not re.fullmatch(r'[0-9A-F]{8}', form):
                raise ValueError('invalid_actor_identity')
            position, rotation = ref['position'], ref['rotation']
            if position.get('present') is False or rotation.get('unit', 'degrees') != 'degrees':
                raise ValueError('invalid_actor_placement')
            xyz = [float(position[k]) for k in 'xyz']
            angles = [math.radians(float(rotation[k])) for k in 'xyz']
            # ACHR headings increase clockwise from +Y. The preview matrix is
            # Rz * Ry * Rx on column vectors, i.e. counterclockwise about +Z.
            angles[2] = -angles[2]
            if not all(math.isfinite(v) for v in xyz + angles):
                raise ValueError('invalid_actor_placement')
            parts = graph.parts(ref, info)
            info.update(translation=xyz, angles_radians=angles)
            for i, part in enumerate(parts):
                key = f'actor-{form}-{i:02}'
                info['parts'].append({**part, 'instance_id':key})
                rows.append({'refr':form,'base':info['npc'],'instance_id':key,'model':part['model'],
                             'translation':xyz,'angles':angles,'scale':info['scale']})
        except (KeyError, ValueError, TypeError, OverflowError, RuntimeError) as exc:
            # An unsupported template/race must not make a furnished cell disappear.
            info['degraded'] = str(exc)[:160]
    return rows, actors


def mark_exported(actors, scene):
    drawn = {draw['instance_id'] for draw in scene.get('draws', [])}
    for actor in actors:
        for part in actor['parts']:
            part['exported'] = part['instance_id'] in drawn
        if not actor.get('degraded') and not all(p['exported'] for p in actor['parts']):
            actor['degraded'] = 'actor_parts_not_exported'
