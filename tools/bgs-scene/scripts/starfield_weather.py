"""Read the winning Starfield WRLD/BIOM/CLMT/WTHR weather for a deterministic daylight preview.

Starfield's chain is the same climate shape FO4 uses, with two differences that decide
what this module may claim:

* the climate hangs off the worldspace itself (`CNAM`), with the planet biome (`BNAM` ->
  `BIOM.ENAM`) as the fallback, and `WLST` entries are the same `Weather / Chance /
  Global` triples;
* `WTHR.NAM0` sky colours are **not** the visible sky. New Atlantis authors
  `Sky-Upper = RGB(17,18,20)` and `Horizon = RGB(0,0,0)` for its 100% "pleasant" weather,
  because the game paints the daylight sky with the planet's atmosphere model
  (`ATMO` Rayleigh/Mie/density) and an image space (`IMGS`), neither of which this
  preview decodes. The authored haze and sun colours are bright and usable as-is.

So the preview keeps the authored hue of each sky slot and applies a declared neutral
daylight level, records both the authored and the prepared value, and names every field
it could not read. Nothing here simulates weather transitions.
"""
import math
import re

from exterior_water import _field, _get, _ref_id, _winner

SCHEMA = 'bgs-scene-exterior-weather/v1'
RGB = re.compile(r'RGB\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\)')
# WTHR.NAM0 carries eight day samples; the second one is the Day sample, the same
# index the classic FO4/TES5 reader uses.
DAY_SAMPLE = 1
SKY_SLOTS = ('Sky-Upper', 'Sky-Lower', 'Horizon')
AUTHORED_BRIGHT_SLOTS = ('Sun', 'Sunlight', 'Fog Near', 'Fog Far')
# Neutral daylight level applied to the authored sky hue, per slot. Declared here so a
# receipt can name it instead of a hidden constant inside the renderer.
DAY_LEVEL = {'Sky-Upper': 0.55, 'Sky-Lower': 0.62, 'Horizon': 0.80}
# Below this authored luminance the record is not a daylight sky: Starfield paints the
# visible daylight sky with the planet atmosphere and an image space, so its own
# `Sky-Upper/Lower/Horizon` stay near-black and must not be promoted to a day gradient.
# The preview then keeps the renderer's neutral daylight sky and only takes the fog,
# haze and sun colours, which the record does author at daylight brightness.
DAYLIGHT_FLOOR = 0.25
# Our fog is Godot's distance fog, the game's is a volumetric model: the authored
# `Day - Max` (0.9 for New Atlantis) drives a much denser near field than the game,
# so the preview scales it by a declared factor instead of pretending the models match.
FOG_PREVIEW_FACTOR = 0.5
# Atmosphere optics map onto Godot's PhysicalSkyMaterial. The reference values are the
# ones this dataset authors for a comfortable habitable planet (Rayleigh 0.0025, Mie
# 0.001, average density 0.25); Godot's defaults for an Earth-like sky are Rayleigh 2.0,
# Mie 0.005 and turbidity 10, so the mapping is a ratio for the coefficients and a
# monotone density ramp for turbidity. Declared here, repeated in the receipt.
ATMOSPHERE_REFERENCE = {'rayleigh': 0.0025, 'mie': 0.001, 'density': 0.25}
GODOT_RAYLEIGH = 2.0
GODOT_MIE = 0.005
GODOT_TURBIDITY = 10.0
DEFAULT_FOG_FLOOR_M = 0.0


def rgb(text, index=DAY_SAMPLE):
    """One authored colour sample: the Day row when the struct carries a day series."""
    out = [[int(v) for v in match.groups()] for match in RGB.finditer(str(text or ''))]
    out = [c for c in out if max(c) <= 255]
    if not out:
        return None
    return out[index] if len(out) > index else out[0]


def unit(rgb_value):
    return [round(c / 255.0, 6) for c in rgb_value]


def hue(rgb_value):
    """Authored hue with its own level removed, so a near-black record keeps its cast."""
    peak = max(rgb_value) if rgb_value else 0
    if peak <= 0:
        return None
    return [round(c / peak, 6) for c in rgb_value]


def prepared_sky(sky_hue, level):
    if sky_hue is None:
        return None
    value = [round(min(1.0, c * level), 6) for c in sky_hue]
    return [int(round(c * 255.0)) for c in value]


def luminance(rgb_value):
    if not rgb_value:
        return 0.0
    return round(sum(rgb_value) / (3.0 * 255.0), 6)


def select_weather(entries):
    """Highest positive unconditional chance wins; ties keep the declared order."""
    best = None
    for order, (locator, chance, global_ref) in enumerate(entries):
        if global_ref or chance <= 0:
            continue
        if best is None or chance > best[1]:
            best = (locator, chance, order)
    return (best[0], best[1]) if best else (None, 0)


def text(row):
    row = row or {}
    return row['value'] if 'value' in row else row.get('summary')


def number(value, default=None):
    try:
        value = float(value)
        return value if math.isfinite(value) else default
    except (TypeError, ValueError):
        return default


def atmosphere_parameters(rayleigh=None, mie=None, density=None, haze=None):
    """Map authored atmosphere optics onto Godot PhysicalSkyMaterial parameters.

    Coefficients are ratios against ATMOSPHERE_REFERENCE; turbidity is a monotone ramp on
    the authored density (0 -> clear, the reference density -> Godot's default 10). A
    missing field falls back to the reference value so the sky stays a habitable one and
    the receipt can say which fields were neutral.
    """
    # Provenance follows the caller: an absent field is neutral, a present field is the
    # record's value even when it happens to equal the reference.
    neutral = []
    if not rayleigh:
        neutral.append('rayleigh')
        rayleigh = ATMOSPHERE_REFERENCE['rayleigh']
    if not mie:
        neutral.append('mie')
        mie = ATMOSPHERE_REFERENCE['mie']
    if density is None:
        neutral.append('density')
        density = ATMOSPHERE_REFERENCE['density']
    turbidity = round(max(1.0, min(20.0, 2.0 + 32.0 * float(density))), 3)
    params = {
        'rayleigh_coefficient': round(GODOT_RAYLEIGH * rayleigh / ATMOSPHERE_REFERENCE['rayleigh'], 4),
        'mie_coefficient': round(GODOT_MIE * mie / ATMOSPHERE_REFERENCE['mie'], 6),
        'turbidity': turbidity,
        'sun_disk_scale': 0.6,
        # IMGS exposure is not decoded, so the authored radiance has no scale here. A
        # neutral 1.0 renders slate grey for a hazy habitable planet; this declared
        # daylight lift keeps the zenith at least as bright as the unweathered blue sky
        # the view builds on its own. Replaced by the authored exposure once IMGS decodes.
        'energy_multiplier': 2.4,
    }
    if haze:
        # The authored far-fog colour is the haze cast the record actually writes at
        # daylight brightness; use it as the Mie tint instead of Godot's neutral grey.
        params['mie_color'] = [round(c / 255.0, 6) for c in haze]
    return {'godot': params, 'neutral_fields': neutral,
            'mapping': 'coefficients are ratios against Rayleigh %.4f / Mie %.4f; turbidity = clamp(2 + 32 * density, 1, 20)'
                       % (ATMOSPHERE_REFERENCE['rayleigh'], ATMOSPHERE_REFERENCE['mie'])}


def _fields(pipe, locator, path=None, limit=120):
    args = {**locator, 'limit': limit}
    if path is not None:
        args['path'] = path
    reply = _get(pipe, 'elements.children', args, optional=True)
    if reply.get('truncated'):
        raise ValueError('incomplete weather element list')
    return [row.get('object', {}) for row in reply.get('children', [])]


def _loc(file, form_id):
    return {'file': file, 'formId': form_id}


def _locator(record):
    return {'file': record.get('file', 'Starfield.esm'), 'formId': record['formId']}


def _by_name(rows, name):
    # Exact first: NAM0 carries both `Sun` and `Sunlight`, and a prefix test would
    # hand the sun disk the directional light's colour.
    for row in rows:
        if str(row.get('name', '')) == name:
            return row
    for row in rows:
        if str(row.get('name', '')).startswith(name):
            return row
    return None


def _linked(pipe, value, signature):
    # An all-zero FormID is the record's own null placeholder, not a reference.
    found = _ref_id(text(value), signature)
    return None if found is None or found == '00000000' else found


def _climate(pipe, file, worldspace):
    world = _winner(pipe, {'file': file, 'formId': worldspace})
    rows = _fields(pipe, world)
    climate = _linked(pipe, _field(rows, 'CNAM'), 'CLMT')
    source = 'WRLD CNAM'
    biome = _linked(pipe, _field(rows, 'BNAM'), 'BIOM')
    if climate is None and biome is not None:
        biome_rows = _fields(pipe, _loc(file, biome))
        climate = _linked(pipe, _field(biome_rows, 'ENAM'), 'CLMT')
        source = 'BIOM ENAM (WRLD has no CNAM)'
    return world, rows, climate, biome, source


PLANET_TOKEN = re.compile(r'_P([A-Za-z0-9]+)(?:_|$)')


def _worldspace_planet(pipe, file, world_rows):
    """Planet behind a worldspace.

    No record field links WRLD to PNDT directly. The authored chain that does exist is
    `WRLD.XLCN -> LCTN` up its `PNAM` parents until a location carries `XNAM - Star ID`
    and `YNAM - Planet ID`; those identify a planet by name in the location Editor ID
    (`S<System>_P<Planet>_Surface`). The PNDT is then looked up by the authored
    `<Planet>PlanetData` convention and verified against its own `ANAM - Name`, so a
    convention that does not hold degrades to neutral instead of inventing a planet.
    """
    location = _ref_id(text(_field(world_rows, 'XLCN')), 'LCTN')
    seen = 0
    while location is not None and seen < 6:
        rows = _fields(pipe, _loc(file, location), limit=40)
        has_star = _by_name(rows, 'XNAM - Star ID') is not None
        has_planet = _by_name(rows, 'YNAM - Planet ID') is not None
        if has_star and has_planet:
            token = PLANET_TOKEN.search(str(text(_field(rows, 'EDID')) or ''))
            return _planet_by_name(pipe, file, token.group(1)) if token else None
        parent = _ref_id(text(_by_name(rows, 'PNAM - Parent Location')), 'LCTN')
        if parent is None or parent == location:
            return None
        location = parent
        seen += 1
    return None


def _planet_by_name(pipe, file, name):
    reply = _get(pipe, 'records.apply_filter',
                 {'files': [file], 'signatures': ['PNDT'],
                  'editorIdRegex': '^%sPlanetData$' % re.escape(name), 'drainAll': True}, optional=True)
    # The daemon answers `records.apply_filter` with `hits` carrying a locator.
    hits = reply.get('hits') or []
    if len(hits) != 1:
        return None
    form = str((hits[0].get('locator') or {}).get('formId') or '')
    if not form:
        return None
    body = _fields(pipe, _loc(file, form), path='[7]', limit=20)
    authored = str(text(_by_name(body, 'ANAM - Name')) or '')
    if authored.casefold() != name.casefold():
        return None
    return form


def _planet_atmosphere(pipe, file, planet):
    """Planet atmosphere optics (PNDT Body -> INAM -> ATMO), when readable."""
    body = _fields(pipe, _loc(file, planet), path='[7]', limit=20)
    if not body:
        return None
    if _by_name(body, 'INAM - Atmosphere') is None:
        return None
    atmosphere = _fields(pipe, _loc(file, planet), path='[7]\\[8]', limit=8)
    if not atmosphere:
        return None
    return {'record': str(text(_by_name(atmosphere, 'Atmosphere')) or '').strip(),
            'form_id': _ref_id(text(_by_name(atmosphere, 'Atmosphere')), 'ATMO'),
            'density': number(text(_by_name(atmosphere, 'Avg Density Frac.'))),
            'rayleigh': number(text(_by_name(atmosphere, 'Rayleight Scattering Coefficient'))),
            'mie': number(text(_by_name(atmosphere, 'Mie Scattering Coefficient')))}


def collect(pipe, data_dir, file, worldspace, planet=None):
    world, world_rows, climate, biome, source = _climate(pipe, file, worldspace)
    if climate is None:
        return {'availability': 'unavailable',
                'reason': 'worldspace has neither CNAM climate nor a biome ENAM climate'}
    climate_rows = _fields(pipe, _loc(file, climate))
    list_row = _by_name(climate_rows, 'WLST - Weather Types')
    if list_row is None:
        return {'availability': 'unavailable', 'climate': str(text(_field(climate_rows, 'EDID')) or ''),
                'reason': 'climate has no WLST weather list; the WSLT settings list stores its weathers inside reflection blobs this daemon reports only as truncated text'}
    entries = []
    for entry in _fields(pipe, _loc(file, climate), path=list_row['path'], limit=40):
        rows = _fields(pipe, _loc(file, climate), path=entry['path'], limit=6)
        locator = _linked(pipe, _by_name(rows, 'Weather'), 'WTHR')
        chance = int(number(text(_by_name(rows, 'Chance')), 0) or 0)
        global_ref = _linked(pipe, _by_name(rows, 'Global'), 'GLOB')
        entries.append((locator, chance, global_ref))
    chosen, chance = select_weather(entries)
    if chosen is None:
        return {'availability': 'unavailable', 'reason': 'no unconditional weather with positive chance'}
    weather_rows = _fields(pipe, _loc(file, chosen))
    names = _fields(pipe, _loc(file, chosen), path=str(_by_name(weather_rows, 'NAM0 - Weather Colors')['path']), limit=40)
    fog_row = _by_name(weather_rows, 'FNAM - Fog Distance')
    fog_rows = _fields(pipe, _loc(file, chosen), path=fog_row['path'], limit=40) if fog_row is not None else []
    authored = {}
    for slot in SKY_SLOTS + AUTHORED_BRIGHT_SLOTS:
        value = rgb(text(_by_name(names, slot)))
        if value is not None:
            authored[slot] = value
    if not all(slot in authored for slot in SKY_SLOTS):
        return {'availability': 'unavailable', 'reason': 'NAM0 is missing an authored sky slot'}
    prepared = {}
    degraded = {'authored_luminance': {}}
    for slot in SKY_SLOTS:
        degraded['authored_luminance'][slot] = luminance(authored[slot])
    for slot in ('Fog Near', 'Fog Far', 'Sun', 'Sunlight'):
        if slot in authored:
            prepared[slot] = authored[slot]
    fog = {str(row.get('name', '')).strip(): number(text(row)) for row in fog_rows}
    # Starfield distances are metres, so no preview floor is needed; the classic 4096 BU
    # floor exists only because Skyrim authors a zero near distance.
    fog['begin_floor'] = DEFAULT_FOG_FLOOR_M
    fog['units'] = 'metres'
    fog['preview_factor'] = FOG_PREVIEW_FACTOR
    layers = _by_name(weather_rows, 'LNAM - Max Cloud Layers')
    cloud_type = _by_name(weather_rows, 'CLDC - Cloud Type')
    disabled = _by_name(weather_rows, 'NAM1 - Disabled Cloud Layers')
    clouds = []
    degraded['clouds'] = 'record declares no usable cloud layer' if (
        int(number(text(layers), 0) or 0) <= 0 and _linked(pipe, cloud_type, 'CLDC') is None) else \
        'cloud layers are described inside reflection data this preview does not decode'
    degraded['sky_colors'] = ('visible sky is Godot PhysicalSkyMaterial driven by the atmosphere optics below; '
        'the authored NAM0 sky colours stay unreferenced because they are not a daylight sky '
        '(max slot luminance %.3f) and the game paints the sky with an atmosphere model and an image space '
        'whose exposure is not decoded, so energy_multiplier is a declared daylight lift' %
        (max(degraded['authored_luminance'].values()) if degraded['authored_luminance'] else 0.0))
    degraded['fog'] = ('Godot distance fog scaled by the declared preview factor %.2f: the authored Day - Max '
                       'is a maximum for the game volumetric fog, not a distance-fog density' % FOG_PREVIEW_FACTOR)
    planet = planet or _worldspace_planet(pipe, file, world_rows)
    if planet is None:
        optics = atmosphere_parameters(haze=authored.get('Fog Far'))
        optics['source'] = 'neutral: the worldspace carries no readable planet link'
    else:
        atmosphere = _planet_atmosphere(pipe, file, planet)
        if atmosphere is None:
            optics = atmosphere_parameters(haze=authored.get('Fog Far'))
            optics['source'] = 'neutral: planet %s has no readable atmosphere block' % planet
        else:
            optics = atmosphere_parameters(atmosphere.get('rayleigh'), atmosphere.get('mie'),
                                           atmosphere.get('density'), haze=authored.get('Fog Far'))
            optics['source'] = 'authored: %s' % atmosphere.get('record', planet)
    degraded['atmosphere'] = optics['source'] + (
        ' (neutral fields: %s)' % ','.join(optics['neutral_fields']) if optics['neutral_fields'] else '')
    degraded['sun_direction'] = 'deterministic preview sun rig; the record gives orbital elements and no absolute sun vector at a fixed clock'
    degraded['sun_exposure'] = 'radiance level not authored in WTHR; the renderer keeps its own sun energy'
    return {'availability': 'authored',
            'worldspace': {'file': file, 'formId': worldspace,
                           'editor_id': str(text(_field(world_rows, 'EDID')) or '')},
            'biome': str(text(_field(world_rows, 'BNAM')) or ''),
            'climate': str(text(_field(climate_rows, 'EDID')) or ''),
            'climate_form': climate,
            'selection': f'{source}; WLST highest positive unconditional chance',
            # Top-level identity keeps the shared renderer contract (record + editor ids).
            'editor_id': str(text(_field(weather_rows, 'EDID')) or ''),
            'weather': {'file': file, 'formId': chosen,
                        'editor_id': str(text(_field(weather_rows, 'EDID')) or '')},
            'chance': chance,
            'color': prepared,
            'authored_color': authored,
            'fog': fog,
            'clouds': clouds,
            'atmosphere': optics,
            'degraded': degraded}


def preview(pipe, args):
    """Read once on the active pipe; absent fields leave the existing lighting intact."""
    try:
        return collect(pipe, args.data_dir, args.file, args.worldspace)
    except (ValueError, KeyError) as error:
        return {'availability': 'unavailable', 'reason': str(error)[:200]}


def build(out, doc):
    """Publish the preview packet. This preview references no authored texture."""
    import bgs_scene_worker as W
    from pathlib import Path
    file = Path(out) / 'weather.json'
    W.write_new_json(file, dict(schema=SCHEMA, **dict(doc)))
    return W.pin(file)
