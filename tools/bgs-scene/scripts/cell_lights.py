"""Build the exporter's `--light-list` from one `cell.references` reply.

This is the product module for zero-configuration lighting: the worker already has the
cell roster, and a light list is derived from it without the caller passing anything.

    document = collect(cell_refs, children, file)
    text = render_text(document)

`cell_refs` is the `result` object of a `cell.references` reply, or the combined
roster from `fetch_cell_references`. For TES5 and FO4, inline `baseLight`, `lightRadius`
and `cellLighting` avoid `elements.children`; `children(file, formId, path)` serves
only as the fallback when those fields are unavailable.

Field names come from xEdit's own element labels (measured 2026-12-10 against the
Sleeping Giant Inn): a LIGH's `DATA - Data` struct carries Radius / Color{Red,Green,Blue}
/ Flags / Time, and a cell's `XCLL - Lighting` carries the ambient, directional and fog
block. A cell that inherits from an `LTMP` template names it; the template's own copy of
the block is read as well because those inherited fields win at runtime.

Output document (bgs-scene-lights/v1):

    {"schema","game","units","cell":{"file","formId","editorId","interior"},
     "cellLighting":{"local":{...},"template":{"formId","values"},"effective":{...}},
     "lights":[{"id","formId","base","baseEditorId","kind","position","rotationDegrees",
                "scale","radius","radiusSource","xrdsRaw","color","flags","fadeTime",
                "value","weight","flicker":{"period","intensity","movement"},
                "initiallyDisabled","deleted"}]}

Lengths are native game units, angles degrees, colours 0..1 (authored 0..255 divided by
255, no colour-space transform).
"""
import json
import math
import os
import re

from starfield_ref_math import package_placement_matrix

SCHEMA = "bgs-scene-lights/v1"
LIGHT_ROW_SCHEMA = "bgs-scene-light-list/v1"
MAX_WALK_DEPTH = 5
# A light REFR only contributes its XRDS radius override, which is a direct child of the
# record: no recursion at all.
LIGHT_REF_DEPTH = 0
# Only these structs are worth a round trip. Anything else (record header, object bounds,
# the position/rotation block, the flag name list) is a leaf for this module's purposes.
CONTAINERS = (
    "data - data", "color", "flicker effect",
    "xcll - lighting", "ambient color", "directional color", "fog color near",
    "fog color far", "specular", "data - lighting template", "ambient colors",
)
# Element subtrees that carry nothing this module reads. `Ambient Colors|Directional` is the
# six-way authored cube that no consumer of a light list needs; the reachability walk used to
# descend into it and cost ~40 round trips per cell.
PRUNED_PATHS = ("ambient colors|directional",)


# --------------------------------------------------------------------------- element tree


def _segments(key):
    return [part.strip().lower() for part in key.split("|")]


def _descend(key):
    """Only a whitelisted struct, without prune hits, is worth another round trip."""
    segments = _segments(key)
    joined = "|".join(segments)
    if any(blocked in joined for blocked in PRUNED_PATHS):
        return False
    return segments[-1] in CONTAINERS


def _flatten(children, file, form_id, path="", prefix="", depth=0, max_depth=MAX_WALK_DEPTH, out=None):
    if out is None:
        out = {}
    for node in children(file, form_id, path) or []:
        obj = node.get("object") or {}
        locator = node.get("locator") or {}
        name = str(obj.get("name") or "")
        sub = str(locator.get("path") or "")
        if not sub or obj.get("kind") in ("child_group", "record"):
            continue
        key = (prefix + "|" + name) if prefix else name
        value = obj.get("value")
        if value is None:
            value = obj.get("editValue")
        if value is not None:
            # A node that carries a value is a leaf for this purpose: recursing into it
            # (the flag name list, the Inherits list) costs a round trip and adds nothing.
            out[key] = value
        elif depth < max_depth and _descend(key):
            _flatten(children, file, form_id, sub, key, depth + 1, max_depth, out)
    return out


def find(fields, *words, last=None, under=None):
    """Value of the first key whose segments contain every word (case-insensitive).

    `last` pins the final segment, `under` requires a word in the parent segments, which
    is how the LIGH `DATA` flags are kept apart from the record header's 64-bit flag dump.
    """
    for key, value in fields.items():
        segments = _segments(key)
        if last is not None and segments[-1] != last.lower():
            continue
        if under is not None and not any(under.lower() in s for s in segments[:-1]):
            continue
        if all(any(word.lower() in s for s in segments) for word in words):
            return value
    return None


def number(text, default=None):
    if text is None:
        return default
    match = re.search(r"-?\d+(?:\.\d+)?", str(text))
    return float(match.group(0)) if match else default


def color(fields, *words):
    """A colour struct's Red/Green/Blue children as 0..1 floats, or None."""
    channels = []
    for channel in ("red", "green", "blue"):
        value = find(fields, *words, last=channel)
        channels.append(number(value))
    if any(c is None for c in channels):
        return None
    if max(channels) > 1.0:
        channels = [c / 255.0 for c in channels]
    return [round(c, 6) for c in channels]


# --------------------------------------------------------------------------- record parsing


def parse_ligh(fields):
    """The draw-relevant part of a LIGH record."""
    flags_text = str(find(fields, "flags", last="flags", under="data") or "")
    flicker = {
        "period": number(find(fields, "flicker", "period")),
        "intensity": number(find(fields, "flicker", "intensity")),
        "movement": number(find(fields, "flicker", "movement")),
    }
    return {
        "radius": number(find(fields, "radius", last="radius", under="data")),
        "color": color(fields, "color"),
        "flagsText": flags_text,
        # Older daemons provide names here, not the raw mask. Do not re-encode them.
        "flags": None,
        "fadeTime": number(find(fields, "time", last="time")),
        "value": number(find(fields, "value", last="value")),
        "weight": number(find(fields, "weight", last="weight")),
        "flickerPeriod": flicker["period"],
        "flickerIntensity": flicker["intensity"],
        "flickerMovement": flicker["movement"],
    }


def parse_xcll(fields):
    """A cell (or lighting template) XCLL block."""
    inherits = str(find(fields, "inherits") or "")
    return {
        "ambient": color(fields, "ambient", "color"),
        "directionalColor": color(fields, "directional", "color"),
        "fogColorNear": color(fields, "fog color near"),
        "fogColorFar": color(fields, "fog color far"),
        "fogNear": number(find(fields, "fog near")),
        "fogFar": number(find(fields, "fog far")),
        "fogMax": number(find(fields, "fog max")),
        "fogPower": number(find(fields, "fog power")),
        "fogClipDistance": number(find(fields, "fog clip")),
        "directionalRotationXY": number(find(fields, "directional rotation xy")),
        "directionalRotationZ": number(find(fields, "directional rotation z")),
        "directionalFade": number(find(fields, "directional fade")),
        "specular": color(fields, "specular"),
        "fresnelPower": number(find(fields, "fresnel")),
        "lightFadeBegin": number(find(fields, "light fade begin")),
        "lightFadeEnd": number(find(fields, "light fade end")),
        "inherits": [part.strip() for part in inherits.split(",") if part.strip()],
    }


# --------------------------------------------------------------------------- collection


def select_light_refs(cell_refs):
    """REFR rows whose base is a LIGH; deleted rows are dropped, disabled ones are kept."""
    selected = []
    for ref in cell_refs.get("references") or []:
        base = ref.get("base") or {}
        if base.get("signature") != "LIGH":
            continue
        if ref.get("deleted"):
            continue
        selected.append(ref)
    return selected


def fetch_cell_references(call, file, form_id, grid=None, max_refs=20000, limit=2000):
    """Read one cell's references with `includeLightRadius`, paging until exhausted.

    `call(command, args)` is the daemon pipe call. The option rides on `cell.references`
    (contract 0.35) and only adds `lightRadius` to LIGH rows, so a daemon that predates it
    answers exactly as before and the walk in `collect` still supplies the radius.
    """
    rows = []
    offset = 0
    while True:
        args = {"file": file, "formId": form_id, "maxRefs": max_refs,
                "includeLightRadius": True}
        if grid is not None:
            args["grid"] = list(grid)
        if offset:
            args["offset"] = offset
        reply = call("cell.references", args) or {}
        if not reply.get("ok"):
            raise RuntimeError("cell.references failed: %s" % (reply.get("error"),))
        result = reply.get("result") or {}
        page = result.get("references") or []
        rows.extend(page)
        offset += len(page)
        if not page or not result.get("hasMore"):
            break
    return {"cell": result.get("cell") or {}, "cellLighting": result.get("cellLighting"),
            "references": rows}


def collect(cell_refs, children, file, game="skyrim-se-classic", cache=None, max_depth=MAX_WALK_DEPTH):
    """Build the bgs-scene-lights/v1 document for one cell.

    `children(file, formId, path)` -> element nodes; `cache` is an optional dict reused
    across calls so a worker walking many cells does not re-read the same LIGH.
    """
    cache = {} if cache is None else cache
    cell = cell_refs.get("cell") or {}
    cell_file = cell.get("file") or file
    cell_id = cell.get("formId") or ""

    def fields_of(form_id):
        if form_id not in cache:
            cache[form_id] = _flatten(children, cell_file, form_id, max_depth=max_depth)
        return cache[form_id]

    lights = []
    ligh_cache = {}
    for ref in select_light_refs(cell_refs):
        base = ref.get("base") or {}
        ligh_id = base.get("formId")
        row_base = ref.get("baseLight")
        if isinstance(row_base, dict) and row_base:
            # Use the producer's game-specific fields without deriving flag semantics
            # from the integer (flagsBinary is xEdit's own textual rendering).
            flicker = row_base.get("flicker") or {}
            data = {**row_base, "flickerPeriod": flicker.get("period"),
                    "flickerIntensity": flicker.get("intensityAmplitude"),
                    "flickerMovement": flicker.get("movementAmplitude")}
        else:
            if ligh_id not in ligh_cache:
                ligh_cache[ligh_id] = parse_ligh(fields_of(ligh_id))
            data = ligh_cache[ligh_id]
        # Contract 0.35 can put the REFR's XRDS radius on the reference row itself
        # (`cell.references {includeLightRadius:true}`). When it is there the per-light children
        # walk disappears; when it is absent the walk below still yields the same number.
        radius, radius_source, xrds = data.get("radius"), "ligh_data", None
        row_radius = ref.get("lightRadius")
        radius_from_row = False
        if isinstance(row_radius, dict):
            if row_radius.get("present") and row_radius.get("value") is not None:
                xrds = float(row_radius["value"])
                if abs(xrds) > 1.0:
                    radius, radius_source, radius_from_row = abs(xrds), "xrds", True
        else:
            # A light REFR is only read for its XRDS radius override, which is a direct child of
            # the record. Walking the rest of the placement record cost ~4 extra round trips per
            # light and found nothing.
            ref_fields = _flatten(children, cell_file, ref["formId"], max_depth=LIGHT_REF_DEPTH)
            xrds = number(find(ref_fields, "xrds"))
            if xrds is not None and abs(xrds) > 1.0:
                radius, radius_source = abs(xrds), "xrds"
            radius_from_row = False
        position = ref.get("position") or {}
        rotation = ref.get("rotation") or {}
        lights.append({
            "id": ref.get("formId"),
            "formId": ref.get("formId"),
            "base": ligh_id,
            "baseEditorId": base.get("editorId"),
            "kind": "omni",
            "position": [round(float(position.get("x", 0.0)), 4),
                         round(float(position.get("y", 0.0)), 4),
                         round(float(position.get("z", 0.0)), 4)],
            "rotationDegrees": [round(float(rotation.get("x", 0.0)), 3),
                                round(float(rotation.get("y", 0.0)), 3),
                                round(float(rotation.get("z", 0.0)), 3)],
            "scale": float(ref.get("scale") or 1.0),
            "radius": radius,
            "radiusSource": radius_source,
            "radiusFromRow": radius_from_row,
            "xrdsRaw": xrds,
            "color": data.get("color"),
            "flags": data.get("flags"),
            "flagsBinary": data.get("flagsBinary"),
            "flagsText": data.get("flagsText"),
            "fadeTime": data.get("fadeTime"),
            "value": data.get("value"),
            "weight": data.get("weight"),
            "flicker": {"period": data["flickerPeriod"], "intensity": data["flickerIntensity"],
                        "movement": data["flickerMovement"]},
            "initiallyDisabled": bool(ref.get("initiallyDisabled")),
            "deleted": bool(ref.get("deleted")),
        })

    cell_lighting = cell_refs.get("cellLighting")
    if not isinstance(cell_lighting, dict):
        cell_fields = fields_of(cell_id)
        local = parse_xcll(cell_fields)
        template = {"formId": None, "values": None}
        match = re.search(r"\[LGTM:([0-9A-Fa-f]{8})\]", str(find(cell_fields, "ltmp") or ""))
        if match:
            template = {"formId": match.group(1),
                        "values": parse_xcll(fields_of(match.group(1)))}
        cell_lighting = {"local": local, "template": template}
    flags = cell_refs.get("cell") or {}
    # The reply spells this either way: an explicit `interior`, or the worldspace marker
    # `exterior: false`. Both mean the cell is an interior.
    interior = bool(flags.get("interior")) or flags.get("exterior") is False
    return {
        "schema": SCHEMA,
        "game": game,
        "units": {"length": "native game units (BU)", "angle": "degrees",
                  "color": "0..1, authored 0..255 divided by 255"},
        "cell": {"file": cell.get("file") or file, "formId": cell_id,
                 "editorId": cell.get("editorId"), "interior": interior},
        "cellLighting": cell_lighting,
        "lights": lights,
    }


def native_interior_shadow_roles(pages, game):
    """Authoritative inline LIGH flags only; legacy text lists do not qualify."""
    if game not in {"skyrim-ng", "skyrim-se-classic", "fallout4"} or not pages:
        return {}
    cell = pages[0].get("cell") or {}
    if cell.get("exterior") is not False and cell.get("interior") is not True:
        return {}
    result = {}
    for page in pages:
        for ref in select_light_refs(page):
            data = ref.get("baseLight") or {}
            flags = data.get("flagsBinary")
            if not isinstance(flags, str) or not re.fullmatch(r"[01]{1,32}", flags):
                continue
            # xEdit emits flagsBinary least-significant bit FIRST, not as
            # conventional big-endian binary (e.g. FO4 0x3001 is 10000000000011).
            # LIGH DATA bits 10–12 are common to these three xEdit dialects.
            role = next((name for bit, name in ((10, "spot"), (11, "hemisphere"), (12, "omni"))
                         if len(flags) > bit and flags[bit] == "1"), None)
            if role and ref.get("formId") and not ref.get("deleted") and not ref.get("initiallyDisabled"):
                result[ref["formId"]] = role
    return result


def starfield_room_return(rows):
    """Mean diffuse return in light-preview units, not a reflection multiplier.

    Each light's projected footprint is a disk. Sample inverse square falloff
    at its RMS radius (r/sqrt(2)); weight by disk area so a small hot emitter
    cannot become a room-wide light. The common disk factor cancels. This is
    an approximation of the indirect field, not a second direct lamp.
    """
    def linear(c):
        return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4

    area = sum(row['radius'] ** 2 for row in rows)
    if area <= 0:
        return [0.0] * 3
    return [sum(row['energy'] * linear(row['color'][channel]) for row in rows) / (area / 2.0)
            for channel in range(3)]


def starfield_room_light(cell_refs):
    """Copy only usable indoor lighting colours. Starfield gravity is not a light fade."""
    if (cell_refs.get('cell') or {}).get('exterior') is not False:
        return None
    lighting = cell_refs.get('cellLighting') or {}
    if not isinstance(lighting, dict):
        return None

    def rgb(value):
        return (isinstance(value, list) and len(value) == 3 and
                all(type(x) in (int, float) and 0 <= x <= 1 for x in value))

    for key in ('effective', 'local'):
        row = lighting.get(key)
        if not isinstance(row, dict) or not rgb(row.get('ambient')):
            continue
        result = {'cell': {'interior': True}, 'source': 'cellLighting.' + key,
                  'ambient': row['ambient']}
        directional = row.get('directionalColor')
        if rgb(directional):
            result['directional'] = {'color': directional, 'fade': 1.0}
        fog, distance = row.get('fogColorNear'), row.get('fogFar')
        if rgb(fog) and type(distance) in (float, int) and math.isfinite(distance):
            result['fog'] = {'color': fog, 'far': distance}
        return result
    return None


def collect_starfield_preview(cell_refs, children):
    """Project actual Starfield lamps without synthesizing TES5/FO4 fog or using XRDS."""
    rows, skipped, bases = [], [], {}

    def number(value, default):
        try:
            value = float(value)
            return value if math.isfinite(value) else default
        except (ValueError, TypeError):
            return default

    def vec(row):
        return [number(row.get(k), 0.0) for k in "xyz"]

    for ref in cell_refs.get("references", []):
        base = ref.get("base") or {}
        if base.get("signature") != "LIGH" or ref.get("deleted") or ref.get("initiallyDisabled"):
            continue
        dat2 = ref.get("baseLight") or {}
        xlig = ref.get("lightData") or {}
        xald = ref.get("areaLight") or {}
        form = ref.get("formId")
        radius = number(dat2.get("radius"), 0.0)
        power = number(dat2.get("luminousPower"), 0.0)
        scale = number(xlig.get("luminousScale"), 1.0)
        if radius <= 0 or power <= 0 or scale <= 0 or not (ref.get("position") or {}).get("present"):
            skipped.append({"formId": form, "reason": "no_positive_DAT2_range_or_flux_or_no_position"})
            continue
        key = (base.get("file"), base.get("formId"))
        if key not in bases:
            typed = {}
            if all(key):
                try:
                    typed = {entry["object"]["name"]: entry["object"] for entry in children(*key, "DAT2")
                             if isinstance(entry.get("object"), dict) and "name" in entry["object"]}
                except (ValueError, OSError):
                    pass
            bases[key] = typed
        typed = bases[key]
        flags = int(number(typed.get("Flags", {}).get("editValue"), 0.0))
        if flags & 0x10:
            skipped.append({"formId": form, "reason": "DAT2_off_by_default"})
            continue
        label = typed.get("Light Type", {}).get("value")
        kind = {"Omnidirectional": "omni", "Shadow Spotlight": "spot", "NonShadow Spotlight": "spot"}.get(label)
        notes = []
        if kind is None:
            notes.append("DAT2_type_unavailable_to_omni")
            kind = "omni"
        color = re.fullmatch(r"RGB\((\d+),\s*(\d+),\s*(\d+)\)", typed.get("Color", {}).get("summary", ""))
        rgb = [min(255, int(x)) / 255.0 for x in color.groups()] if color else [1.0, 1.0, 1.0]
        if not color:
            notes.append("DAT2_RGB_unavailable_to_white")
        if flags & 0x100:
            notes.append("PBR_temperature_not_simulated")
        casts_shadows = label == "Shadow Spotlight"
        if number(xlig.get("fovOffAxis"), 0.0):
            notes.append("off_axis_cone_to_symmetric")
        if number(xlig.get("innerFov"), 0.0) or number(typed.get("Inner FOV", {}).get("value"), 0.0):
            notes.append("inner_cone_to_preview_attenuation")
        width = max(0.0, number(xald.get("width"), 0.0))
        height = max(0.0, number(xald.get("height"), 0.0))
        emitter_radius = max(0.0, number(xald.get("radius"), 0.0))
        range_m = radius * max(0.01, number(ref.get("scale"), 1.0))
        end_cap = number(xlig.get("endDistanceCap"), 0.0)
        if end_cap > 0:
            range_m = min(end_cap, range_m)
        if max(width, height, emitter_radius) > 0:
            notes.append("area_to_enlarged_omni")
            kind = "omni"
            range_m += max(emitter_radius, math.hypot(width, height) * 0.5)
        m = package_placement_matrix([0, 0, 0], [math.radians(a) for a in vec(ref.get("rotation") or {})], 1)
        if kind == "spot":
            notes.append("preview_beam_axis_local_minus_x")
        rows.append({"formId": form, "base": key[1], "kind": kind,
                     "position": vec(ref["position"]), "direction": [-m[0], -m[4], -m[8]],
                     "radius": min(250.0, max(0.05, range_m)), "dat2Radius": radius,
                     "color": rgb, "luminousPowerLm": power, "luminousScale": scale,
                     "energy": min(8.0, power * scale / 2000.0),
                     "falloff": min(4.0, max(0.5, number(dat2.get("falloffExponent"), 1.0))),
                     "halfAngleDegrees": min(89.0, max(1.0, number(dat2.get("fov"), 90.0) * 0.5)),
                     "area": {"width": width, "height": height, "radius": emitter_radius},
                     "castsShadows": casts_shadows, "notes": notes})
    room = starfield_room_light(cell_refs)
    if rows and (cell_refs.get('cell') or {}).get('exterior') is False:
        if room is None:
            room = {'cell': {'interior': True}, 'source': 'DAT2.lamps', 'ambient': [0.0] * 3}
        else:
            room['source'] += ' + DAT2.lamps'
        room['lamp_return_linear'] = starfield_room_return(rows)
    return {"schema": "bgs-scene-starfield-light-preview/v1", "lights": rows, "skipped": skipped,
            **({'room': room} if room else {}),
            "rangePolicy": "DAT2 in preview world metres; XRDS ignored"}


# --------------------------------------------------------------------------- text rendering


def render_text(document):
    """The exporter's `--light-list` body for one document."""
    lighting = document.get("cellLighting") or {}
    local = lighting.get("effective")
    if not isinstance(local, dict):
        local = lighting.get("local") or {}
    cell = document.get("cell") or {}
    lines = [
        "# %s - %s (%s)." % (LIGHT_ROW_SCHEMA, cell.get("editorId") or "cell", cell.get("formId") or "?"),
        "# light <id> <refr> <ligh> <kind> <x> <y> <z> <rx> <ry> <rz> <scale> <radius> <r> <g> <b> <flags>"
        " <flicker period> <flicker intensity> <flicker movement>",
        "# cell  file|formId|editorId|interior <v>|ambient <r> <g> <b>|directional <r> <g> <b> <rx> <ry> <rz> <fade>"
        "|fog <r> <g> <b> <near> <far> <power>",
    ]
    if cell.get("file"):
        lines.append("cell file %s" % cell["file"])
    if cell.get("formId"):
        lines.append("cell formId %s" % cell["formId"])
    if cell.get("editorId"):
        lines.append("cell editorId %s" % cell["editorId"])
    lines.append("cell interior %d" % (1 if cell.get("interior") else 0))
    ambient = local.get("ambient") or [0.0, 0.0, 0.0]
    lines.append("cell ambient %.6f %.6f %.6f" % tuple(ambient))
    directional = local.get("directionalColor") or [0.0, 0.0, 0.0]
    lines.append("cell directional %.6f %.6f %.6f %.4f %.4f %.4f %.4f" % (
        directional[0], directional[1], directional[2],
        local.get("directionalRotationXY") or 0.0, 0.0,
        local.get("directionalRotationZ") or 0.0, local.get("directionalFade") or 0.0))
    fog = local.get("fogColorNear") or [0.0, 0.0, 0.0]
    lines.append("cell fog %.6f %.6f %.6f %.4f %.4f %.4f" % (
        fog[0], fog[1], fog[2], local.get("fogNear") or 0.0,
        local.get("fogFar") or 0.0, local.get("fogPower") or 1.0))
    for light in document.get("lights") or []:
        if light.get("deleted") or light.get("initiallyDisabled"):
            continue
        if light.get("radius") is None:
            continue
        colour = light.get("color") or [0.0, 0.0, 0.0]
        position = light["position"]
        rotation = light["rotationDegrees"]
        flicker = light.get("flicker") or {}
        lines.append(
            "light %s %s %s %s %.4f %.4f %.4f %.4f %.4f %.4f %.4f %.6f %.6f %.6f %.6f %d %.6f %.6f %.6f" % (
                light["id"], light["formId"], light["base"], light.get("kind") or "omni",
                position[0], position[1], position[2], rotation[0], rotation[1], rotation[2],
                light.get("scale") or 1.0, light["radius"], colour[0], colour[1], colour[2],
                int(light.get("flags") or 0),
                flicker.get("period") or 0.0, flicker.get("intensity") or 0.0,
                flicker.get("movement") or 0.0))
    return "\n".join(lines) + "\n"


def write_text(path, document):
    body = render_text(document)
    with open(path, "w", encoding="ascii", newline="\n") as handle:
        handle.write(body)
    return path


def write_document(path, document):
    with open(path, "w", encoding="utf-8", newline="\n") as handle:
        json.dump(document, handle, indent=1, ensure_ascii=False)
    return path
