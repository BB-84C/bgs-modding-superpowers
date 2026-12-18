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
    def __init__(self, pipe, owner, appearances=None):
        self.pipe, self.owner = pipe, owner
        self.records, self.elements = {}, {}
        self.appearances = {} if appearances is None else appearances
        self.native = True

    def native_parts(self, entry, info, *, fallout=False):
        """Resolve the base only once; each ACHR still supplies its own transform."""
        npc = str(entry['base']['formId']).upper().zfill(8)
        if not self.native:
            return self.parts(entry, info)
        data = self.appearances.get(npc)
        if data is None:
            reply = self.pipe.call('actor.appearance', {'file': self.owner(npc), 'formId': npc})
            if not reply.get('ok'):
                if (reply.get('error') or {}).get('code') in ('unknown_command', 'element_not_found'):
                    self.native = False
                    return self.parts(entry, info)
                raise ValueError('actor_read:actor.appearance:' + str((reply.get('error') or {}).get('code')))
            data = reply.get('result')
        if not isinstance(data, dict) or data.get('npc') != npc or data.get('root') != npc:
            raise ValueError('mismatched_actor_appearance')
        traits = data.get('preview_traits', npc)
        owner = self.owner(traits)
        if (not re.fullmatch(r'[^:/\\\x00-\x1f]+\.(?:esm|esp|esl)', owner, re.I)
                or data.get('defining_plugin') != owner):
            raise ValueError('invalid_facegen_owner')
        race, sex, appearance = data['race'], data['sex'], data['appearance']
        if sex not in ('Male', 'Female') or not isinstance(appearance, dict):
            raise ValueError('invalid_actor_appearance')
        # Keep the six decimal places used by the old xEdit display fields. Raw
        # f32 noise on unit heights must not change the existing placement matrix.
        scale = (_number(entry.get('scale')) * round(_number(data['height']), 6)
                 * round(_number(appearance['raceHeights'][sex]), 6))
        info.update(npc=npc, defining_plugin=owner, race=race, sex=sex, scale=scale,
                    outfit=data.get('outfit'), skin=data.get('skin'),
                    mode='actor_bind_pose' if fallout else 'actor_bind_pose_approx')
        if traits != npc:
            info['preview_traits'] = traits
        parts = []
        items = data['parts']
        if fallout and 'addons' in data:
            # FO4's original preview takes direct ARMO entries only, and requires
            # the actor's actual race (not just its armor race). Reapply these
            # projection rules to native candidates before suppressing skin: an
            # outfit rejected here must not hide the underlying body or hands.
            direct = {row.get('item') for row in data.get('outfitItems', [])}
            covered = set()
            items = [item for item in items if item['part'] == 'facegen']
            for item in data['addons']:
                if (not item.get('model') or not item.get('slots') or
                        (race != item.get('race') and race not in item.get('additionalRaces', []))):
                    continue
                if item['part'] == 'outfit':
                    if item.get('armo') not in direct:
                        continue
                    covered.update(item['slots'])
                elif covered.intersection(item['slots']):
                    continue
                items.append(item)
            appearance = {**appearance, 'hair_top_covered': 30 in covered}
        for item in items:
            model = _mesh(item.get('model'))
            if not model or any(c in model for c in '#"'):
                raise ValueError('invalid_actor_model')
            kind = item['part']
            if kind == 'facegen':
                parts.append(dict(part=kind, model=model))
            elif kind in ('outfit', 'skin'):
                parts.append(dict(part=kind, model=model, armo=item['armo'],
                                  arma=item['arma'], slots=item['slots']))
        if not parts or parts[0]['part'] != 'facegen':
            raise ValueError('missing_actor_parts')
        if fallout:
            info['appearance'] = self.native_appearance(appearance)
        if npc not in self.appearances:
            # Cache only the projection consumed above, not raw morph trees,
            # placement, inventory records or a mutable renderer receipt.
            self.appearances[npc] = {key: data[key] for key in (
                'root', 'npc', 'preview_traits', 'defining_plugin', 'race', 'sex',
                'height', 'appearance', 'outfit', 'skin') if key in data}
            self.appearances[npc].update(parts=parts, appearance=appearance)
        return parts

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
                values = [x['object'].get('value') or x['object'].get('summary', '')
                          for x in result.get('children', [])]
            else:
                result = self.read('elements.get', args, optional=True)
                values = result.get('object', {}).get('value')
            self.elements[key] = values
        return self.elements[key]

    def links(self, form, path, signature):
        return [ref for v in self.element(form, path, many=True) if (ref := _form(v, signature))]

    def outfit_armors(self, outfit):
        """OTFT can name nested leveled outfits; don't stack random variants."""
        armors, visited = [], set()

        def visit(value):
            armor = _form(value, 'ARMO')
            if armor and armor not in armors:
                armors.append(armor)
            level = _form(value, 'LVLI')
            if not level or level in visited or len(visited) >= 32:
                return
            visited.add(level)
            entries = self.element(level, 'Leveled List Entries', many=True)
            use_all = 'Use All' in str(self.element(level, 'LVLF') or '').split(', ')
            for item in entries if use_all else entries[:1]:
                visit(item)

        for value in self.element(outfit, 'INAM', many=True):
            visit(value)
        return armors

    def traits(self, npc):
        # A leveled guard often has DefaultRace on the placement's NPC_ and
        # inherits its actual race, sex and FaceGen identity through TPLT.
        seen = set()
        while 'Traits' in str(self.element(npc, 'ACBS\\Template Flags') or '').split(', '):
            if npc in seen or len(seen) >= 16:
                raise ValueError('actor_template_cycle')
            seen.add(npc)
            value = self.element(npc, 'TPLT')
            if level := _form(value, 'LVLN'):
                # Static preview: the first declared NPC entry, not a game roll.
                candidates = self.links(level, 'Leveled List Entries', 'NPC_')
                if not candidates:
                    raise ValueError('actor_template_list')
                npc = candidates[0]
            else:
                npc = _form(value, 'NPC_')
                if not npc:
                    raise ValueError('actor_template_missing')
        return npc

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
        traits = self.traits(npc)
        if traits != npc:
            info['preview_traits'] = traits
        owner = self.owner(traits)
        if not re.fullmatch(r'[^:/\\\x00-\x1f]+\.(?:esm|esp|esl)', owner, re.I):
            raise ValueError('invalid_facegen_owner')
        local = int(traits, 16) & (0xfff if traits.startswith('FE') else 0xffffff)
        flags = self.element(traits, 'ACBS\\Flags')
        if flags is None:
            raise ValueError('missing_actor_flags')
        sex = 'Female' if 'Female' in (v.strip() for v in str(flags).split(',')) else 'Male'
        race = _form(self.element(traits, 'RNAM'), 'RACE')
        if not race:
            raise ValueError('missing_actor_race')
        scale = (_number(entry.get('scale')) * _number(self.element(traits, 'NAM6'))
                 * _number(self.element(race, 'DATA\\' + sex + ' Height')))
        skin = _form(self.element(traits, 'WNAM'), 'ARMO') or _form(self.element(race, 'WNAM'), 'ARMO')
        outfit = _form(self.element(npc, 'DOFT'), 'OTFT')
        info.update(npc=npc, defining_plugin=owner, race=race, sex=sex, scale=scale,
                    outfit=outfit, skin=skin, mode='actor_bind_pose_approx')
        parts = [{'part':'facegen', 'model':f'meshes/actors/character/facegendata/facegeom/{owner.lower()}/{local:08x}.nif'}]
        gear = self.outfit_armors(outfit) if outfit else []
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


def expand(pipe, owner, references, appearances=None):
    graph = ActorGraph(pipe, owner, appearances)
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
            parts = graph.native_parts(ref, info)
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
