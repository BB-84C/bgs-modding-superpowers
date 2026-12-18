"""Read a clothed Starfield actor's third-person bind pose from the live xEdit graph.

The RACE head is a neutral chargen mesh. The NPC's FaceGeom override, facial
phenotypes and the ARMA world morphs are not baked into this approximation.
"""
import math
import re

from tes5_actor_preview import ActorGraph, _form, _mesh, _number


def _nif(value):
    path = _mesh(value)
    return path if path and not any(c in path for c in '#"') else None


class StarfieldActorGraph(ActorGraph):
    def struct_links(self, form, path, field, signature):
        """ARMO.Models may have summaries; RACE.Head Parts only gives row locators."""
        key = ('struct', form, path)
        if key not in self.elements:
            result = self.read('elements.children', {'file': self.winner(form), 'formId': form,
                               'path': path, 'limit': 256}, optional=True)
            if result.get('truncated'):
                raise ValueError('actor_array_truncated:' + path)
            refs = []
            for row in result.get('children', []):
                obj = row['object']
                link = _form(obj.get('value') or obj.get('summary'), signature)
                locator = (row.get('locator') or {}).get('path') or obj.get('path')
                if not link and locator:
                    link = _form(self.element(form, locator + '\\' + field), signature)
                if link and link not in refs:
                    refs.append(link)
            self.elements[key] = refs
        return self.elements[key]

    def head(self, npc, race, sex):
        path = f'Head Parts and Bone Modifiers\\{sex} Data\\Head Parts'
        defaults = self.struct_links(race, path, 'HEAD', 'HDPT')
        by_type = {}
        # Use the RACE's base face and eyes. Hair/eyebrows can come from NPC_,
        # without claiming that these meshes implement the individual's morphs.
        for source, links in [('race', defaults), ('npc', self.links(npc, 'Head Parts', 'HDPT'))]:
            for hdpt in links:
                kind = self.element(hdpt, 'PNAM')
                if kind not in ('Face', 'Left Eye', 'Right Eye', 'Teeth', 'Hair', 'Eyebrows', 'Facial Hair'):
                    continue
                if kind in by_type and kind not in ('Hair', 'Eyebrows', 'Facial Hair'):
                    continue
                model = _nif(self.element(hdpt, 'Model\\MODL'))
                if model:
                    by_type[kind] = dict(part='head', type=kind, source=source, hdpt=hdpt, model=model)
        return list(by_type.values())

    def addon(self, addon, race, sex):
        if (_form(self.element(addon, 'RNAM'), 'RACE') != race
                and race not in self.links(addon, 'Additional Races', 'RACE')):
            return None
        variant = sex
        suffix = 'MOD3' if sex == 'Female' else 'MOD2'
        authored = self.element(addon, f'Biped Model\\{sex} Biped Model\\{suffix}')
        if sex == 'Female' and not authored:
            # Some races share a single third-person model in the first slot
            # (including both the ChildRace hands and its authored outfit).
            variant = 'Male'
            authored = self.element(addon, 'Biped Model\\Male Biped Model\\MOD2')
        model = _nif(authored)
        if not model:
            return None
        flags = str(self.element(addon, 'BO64\\First Person Flags') or '')
        slots = sorted({int(s) for s in re.findall(r'(?:^|,\s*)(\d+)\s*[-–]', flags)})
        morph = _form(self.element(addon, 'NAM6' if variant == 'Female' else 'NAM4'), 'MRPH')
        return dict(arma=addon, model=model, slots=slots, morph=morph, model_variant=variant)

    def parts(self, entry, info):
        npc = str(entry['base']['formId']).upper().zfill(8)
        key = ('flags', npc)
        if key not in self.elements:
            reply = self.read('elements.get', {'file': self.winner(npc), 'formId': npc,
                              'path': 'ACBS\\Flags'}, optional=True)
            obj = reply.get('object') or {}
            # A 64-bit ACBS bitset with no bits set has an edit value but no
            # display string. Only that observed zero means Female is clear;
            # a missing element is still an unresolved actor, not a male NPC.
            flags = obj.get('value')
            if flags is None and obj.get('editValue') == '0' * 64:
                flags = ''
            self.elements[key] = flags
        flags = self.elements[key]
        if flags is None:
            raise ValueError('missing_actor_flags')
        sex = 'Female' if 'Female' in {v.strip() for v in str(flags).split(',')} else 'Male'
        race = _form(self.element(npc, 'RNAM'), 'RACE')
        if not race:
            raise ValueError('missing_actor_race')
        skeleton = _nif(self.element(race, f'Skeleton Data\\{sex} Data\\ANAM'))
        height = self.element(npc, 'NAM4') or self.element(npc, 'NAM6')
        scale = _number(entry.get('scale')) * _number(height) * _number(self.element(race, f'DAT2\\{sex} Height'))
        skin = _form(self.element(npc, 'WNAM'), 'ARMO') or _form(self.element(race, 'WNAM'), 'ARMO')
        outfit = _form(self.element(npc, 'DOFT'), 'OTFT')
        info.update(npc=npc, defining_plugin=self.owner(npc), race=race, sex=sex, scale=scale,
                    outfit=outfit, skin=skin, skeleton=skeleton, mode='actor_bind_pose_approx')
        notes = info['degradations']
        if not skeleton:
            notes.append('starfield_actor_skeleton_missing')
        parts, covered = [], set()
        gear = self.links(outfit, 'INAM', 'ARMO') if outfit else []
        for kind, armors in [('outfit', gear), ('skin', [skin] if skin else [])]:
            for armor in armors:
                for addon in self.struct_links(armor, 'Models', 'MODL', 'ARMA'):
                    item = self.addon(addon, race, sex)
                    if not item or (kind == 'skin' and covered.intersection(item['slots'])):
                        continue
                    # Multiple addons of the same outfit can share BODY; only
                    # the skin underneath is suppressed, never the other pieces.
                    if kind == 'outfit':
                        covered.update(item['slots'])
                    parts.append(dict(part=kind, armo=armor, **item))
        # A race can provide head parts even when its clothing is inherited
        # through a graph we cannot resolve. Never place a head in mid-air.
        if not parts:
            raise ValueError('starfield_actor_body_unresolved')
        if any(p.get('morph') for p in parts):
            notes.append('starfield_body_morph_unapplied')
        try:
            head = self.head(npc, race, sex)
            if head:
                notes.append('starfield_face_morph_unapplied')
                parts.extend(head)
            else:
                notes.append('starfield_default_head_missing')
        except (KeyError, ValueError, TypeError, RuntimeError) as exc:
            notes.append('starfield_default_head_unavailable:' + str(exc)[:120])
        return parts


def expand(pipe, owner, references):
    graph = StarfieldActorGraph(pipe, owner)
    rows, actors = [], []
    for ref in references:
        base = ref.get('base') or {}
        if (ref.get('signature') != 'ACHR' or base.get('signature') != 'NPC_'
                or ref.get('deleted') or ref.get('initiallyDisabled')):
            continue
        form = str(ref.get('formId', '')).upper().zfill(8)
        info = dict(achr=form, editor_id=base.get('editorId'), parts=[], degradations=[])
        actors.append(info)
        try:
            if not re.fullmatch(r'[0-9A-F]{8}', form) or not int(form, 16):
                raise ValueError('invalid_actor_identity')
            pos, rot = ref['position'], ref['rotation']
            if pos.get('present') is False or rot.get('unit', 'degrees') != 'degrees':
                raise ValueError('invalid_actor_placement')
            xyz = [float(pos[k]) for k in 'xyz']
            angles = [math.radians(float(rot[k])) for k in 'xyz']
            angles[2] = -angles[2]  # ACHR clockwise heading -> column-vector rotation.
            if not all(math.isfinite(v) for v in xyz + angles):
                raise ValueError('invalid_actor_placement')
            parts = graph.parts(ref, info)
            info.update(translation=xyz, angles_radians=angles)
            for i, part in enumerate(parts):
                key = f'actor-{form}-{i:02}'
                info['parts'].append(dict(part, instance_id=key))
                rows.append(dict(refr=form, base=info['npc'], instance_id=key, model=part['model'],
                                 translation=xyz, angles=angles, scale=info['scale']))
        except (KeyError, ValueError, TypeError, OverflowError, RuntimeError) as exc:
            info['degraded'] = str(exc)[:160]
    return rows, actors


def rig_map(actors):
    """Logical models are shared. Never let one race's rig silently win a conflict."""
    choices = {}
    for actor in actors:
        for part in actor['parts']:
            choices.setdefault(part['model'], set()).add(actor.get('skeleton'))
    rigs = {path: next(iter(r)) for path, r in choices.items() if len(r) == 1 and None not in r}
    for actor in actors:
        if any(len(choices[p['model']]) > 1 for p in actor['parts']):
            actor['degradations'].append('starfield_shared_model_rig_conflict')
    return rigs
