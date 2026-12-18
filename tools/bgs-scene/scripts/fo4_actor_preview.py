"""Resolve static Fallout 4 actor parts from the live xEdit graph, without reading plugins.

A placed FO4 NPC names no character mesh either. FaceGen is keyed by the *base*
record's defining plugin and local ID, exactly like the TES5 line; what differs is
the worn-gear graph and the height fields:

- ``ARMO`` names its addons through the ``Models`` array (``INDX`` addon index plus
  ``MODL`` armor addon) instead of TES5's ``Armature`` list;
- ``ACBS`` carries the sex flag, and ``NAM4``/``NAM6`` carry the authored height
  range against ``RACE.DATA`` male/female height;
- head parts (``PNAM`` -> ``HDPT``) are recorded by the record but not drawn: the
  FaceGen head mesh carries the authored head geometry;
- every part is drawn at the character's own bind pose, because the NIF reader
  composes ``BSSkin::BoneData`` with the bone nodes' model-space bind and blends the
  authored per-vertex weights. Body, hands, garments and the FaceGen head therefore
  share one model space at the actor origin, and no part needs an empirical offset.
"""
import math
import re

from tes5_actor_preview import ActorGraph, _form, _mesh, _number, mark_exported  # noqa: F401


def _value(row):
    """A child row's own value, or the values of its struct members."""
    if not isinstance(row, dict):
        return None
    obj = row.get('object') or {}
    value = obj.get('value')
    if value not in (None, ''):
        return value
    for child in obj.get('children') or []:
        if not isinstance(child, dict):
            continue
        member = child.get('object') or {}
        if member.get('value') not in (None, ''):
            return member.get('value')
    return None


def _asset(value, folder, suffix):
    path = str(value or '').replace('\\', '/').strip().lower().removeprefix('data/')
    if (not path.endswith(suffix) or any(c in path for c in ':"#') or any(ord(c) < 32 for c in path)
            or any(part in ('', '.', '..') for part in path.split('/'))):
        return None
    return path if path.startswith(folder + '/') else folder + '/' + path


class Fo4ActorGraph(ActorGraph):
    @staticmethod
    def native_appearance(appearance):
        result = {}
        skeleton = _asset(appearance.get('skeleton'), 'meshes', '.nif')
        if skeleton:
            result['skeleton'] = skeleton
        if txst := appearance.get('txst'):
            result['txst'] = txst
            base = (_asset(appearance.get('base'), 'textures', '.dds')
                    or _asset(appearance.get('base'), 'materials', '.bgsm'))
            if base:
                result['base'] = base
        hair = appearance.get('hair') or {}
        if 'index' in hair:
            lut = _asset(hair.get('lut'), 'textures', '.dds')
            index = round(float(hair['index']), 6)
            if 0 <= index <= 1 and (lut or hair.get('lutField') != 'HLTX'):
                result['hair'] = dict(clfm=hair['clfm'], index=index, lut=lut)
        elif 'rgb' in hair and len(hair['rgb']) == 3 and all(0 <= c <= 255 for c in hair['rgb']):
            result['hair'] = dict(clfm=hair['clfm'], rgb=hair['rgb'])
        if result and appearance.get('hair_top_covered'):
            result['hair_top_covered'] = True
        return result

    def rows(self, form, path):
        key = ('rows', form, path)
        if key not in self.elements:
            args = {'file': self.winner(form), 'formId': form, 'path': path}
            self.elements[key] = self.read('elements.children', {**args, 'limit': 128}).get('children', [])
        return self.elements[key]

    def addons(self, armor):
        """ARMO -> ARMA through the Models array; order is the record's draw order.

        A Models row is a sub-record struct, so the daemon answers with a breadcrumb
        locator for its members rather than an inline value: follow that locator to
        read INDX/MODL. A flat row that already carries the value is accepted too.
        """
        out = []
        for row in self.rows(armor, 'Models'):
            addon = _form(_value(row), 'ARMA')
            if addon is None:
                locator = (((row.get('relations') or {}).get('children') or {}).get('locator') or {})
                path = locator.get('path')
                if path:
                    members = self.read('elements.children', {
                        'file': locator.get('file') or self.winner(armor),
                        'formId': locator.get('formId') or armor, 'path': path, 'limit': 16})
                    for member in members.get('children', []):
                        addon = _form((member.get('object') or {}).get('value'), 'ARMA')
                        if addon:
                            break
            if addon and addon not in out:
                out.append(addon)
        return out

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
        return {'arma': addon, 'model': model, 'slots': slots}

    def appearance(self, npc, race, sex):
        # Both skeletal paths have signature ANAM. A signature-only lookup always
        # returns the first (male) row, even for a female actor.
        key = ('skeleton', race, sex)
        if key not in self.elements:
            rows = self.read('elements.children', {'file': self.winner(race), 'formId': race,
                                                   'path': '', 'limit': 128}, optional=True)
            self.elements[key] = next((r['object'].get('value') for r in rows.get('children', [])
                                       if r['object'].get('name') == f'ANAM - {sex} Skeletal Model'), None)
        result = {}
        skeleton = _asset(self.elements[key] or self.element(race, 'ANAM'), 'meshes', '.nif')
        if skeleton:
            result['skeleton'] = skeleton
        txst = _form(self.element(race, 'DFTF' if sex == 'Female' else 'DFTM'), 'TXST')
        if txst:
            result['txst'] = txst
            base = _asset(self.element(txst, 'Textures (RGB/A)\\TX00'), 'textures', '.dds')
            if base:
                result['base'] = base
            else:
                material = _asset(self.element(txst, 'MNAM'), 'materials', '.bgsm')
                if material:
                    result['base'] = material
        clfm = _form(self.element(npc, 'HCLF'), 'CLFM')
        if not clfm:
            return result
        color = str(self.element(clfm, 'CNAM') or '')
        flags = str(self.element(clfm, 'FNAM') or '')
        if 'Remapping Index' in flags:
            # CLFM.CNAM is a normalized coordinate, not an RGB integer in this mode.
            extended = 'Extended LUT' in flags
            lut = _asset(self.element(race, 'HLTX' if extended else 'HNAM'), 'textures', '.dds')
            # Races such as GhoulRace omit HNAM. Their hair shape supplies slot 3.
            try:
                index = float(color)
            except ValueError:
                return result
            if 0 <= index <= 1 and (lut or not extended):
                result['hair'] = {'clfm': clfm, 'index': index, 'lut': lut}
        elif match := re.fullmatch(r'rgba\((\d+),\s*(\d+),\s*(\d+),\s*(\d+)\)', color):
            rgba = [int(x) for x in match.groups()]
            if max(rgba) <= 255:
                result['hair'] = {'clfm': clfm, 'rgb': rgba[:3]}
        return result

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
        # NAM4/NAM6 are the authored height range; the engine rolls inside it, so the
        # preview takes the recorded upper bound instead of inventing a random value.
        npc_height = self.element(npc, 'NAM4') or self.element(npc, 'NAM6') or 1.0
        scale = (_number(entry.get('scale')) * _number(npc_height)
                 * _number(self.element(race, 'DATA\\' + sex + ' Height')))
        skin = _form(self.element(npc, 'WNAM'), 'ARMO') or _form(self.element(race, 'WNAM'), 'ARMO')
        outfit = _form(self.element(npc, 'DOFT'), 'OTFT')
        info.update(npc=npc, defining_plugin=owner, race=race, sex=sex, scale=scale,
                    outfit=outfit, skin=skin, mode='actor_bind_pose')
        try:
            info['appearance'] = self.appearance(npc, race, sex)
        except (KeyError, TypeError, ValueError, RuntimeError) as exc:
            # A modded race may omit its lookups. Do not drop its outfit or its head.
            info['appearance_degraded'] = str(exc)[:160]
        parts = [{'part': 'facegen',
                  'model': f'meshes/actors/character/facegendata/facegeom/{owner.lower()}/{local:08x}.nif'}]
        gear = self.links(outfit, 'INAM', 'ARMO') if outfit else []
        covered = set()
        for kind, armors in [('outfit', gear), ('skin', [skin] if skin else [])]:
            for armor in armors:
                for addon in self.addons(armor):
                    item = self.addon(addon, race, sex)
                    if not item or (kind == 'skin' and covered.intersection(item['slots'])):
                        continue
                    if kind == 'outfit':
                        covered.update(item['slots'])
                    parts.append({'part': kind, 'armo': armor, **item})
        if 30 in covered and info.get('appearance'):
            info['appearance']['hair_top_covered'] = True
        return parts


def expand(pipe, owner, references, appearances=None):
    graph = Fo4ActorGraph(pipe, owner, appearances)
    rows, actors = [], []
    for ref in references:
        base = ref.get('base') or {}
        if (ref.get('signature') != 'ACHR' or base.get('signature') != 'NPC_'
                or ref.get('deleted') or ref.get('initiallyDisabled')):
            continue
        form = str(ref.get('formId', '')).upper().zfill(8)
        info = {'achr': form, 'editor_id': base.get('editorId'), 'parts': []}
        actors.append(info)
        try:
            if not re.fullmatch(r'[0-9A-F]{8}', form):
                raise ValueError('invalid_actor_identity')
            position, rotation = ref['position'], ref['rotation']
            if position.get('present') is False or rotation.get('unit', 'degrees') != 'degrees':
                raise ValueError('invalid_actor_placement')
            xyz = [float(position[k]) for k in 'xyz']
            angles = [math.radians(float(rotation[k])) for k in 'xyz']
            # ACHR headings increase clockwise from +Y; the preview matrix is
            # Rz * Ry * Rx on column vectors, so the Z sign flips once.
            angles[2] = -angles[2]
            if not all(math.isfinite(v) for v in xyz + angles):
                raise ValueError('invalid_actor_placement')
            parts = graph.native_parts(ref, info, fallout=True)
            info.update(translation=xyz, angles_radians=angles)
            for i, part in enumerate(parts):
                key = f'actor-{form}-{i:02}'
                info['parts'].append({**part, 'instance_id': key})
                rows.append({'refr': form, 'base': info['npc'], 'instance_id': key, 'model': part['model'],
                             'translation': list(xyz), 'angles': angles,
                             'scale': info['scale']})
        except (KeyError, ValueError, TypeError, OverflowError, RuntimeError) as exc:
            info['degraded'] = str(exc)[:160]
    return rows, actors
