"""Resolve `terrain.land_layers` LTEX ids to DDS pages (LTEX -> TXST -> TX00 -> DDS).

This is the product step behind the exterior job's `terrain_pages` pin: every LAND layer in
the document names an LTEX record, the LTEX names a TXST (TNAM), and the TXST's TX00 slot is
the diffuse page. The page is materialised once per unique id from the stock archives and
pinned by bytes and sha256, so the Godot job can load it without touching the game files.

Game-agnostic by construction: FO4/TES5 both use LTEX -> TXST -> TX00. A slot whose value is a
BGSM resolves to that material's diffuse through the same local material reader the exporter
uses, so an FO4 landscape material that goes through BGSM still ends up as one DDS page.
"""
import hashlib
import json
import re
from pathlib import Path

from xedit_form_ids import file_slots, owner_slot

TXST_REF = re.compile(r'\[TXST:([0-9A-Fa-f]+)\]')
DDS_PATH = re.compile(r'(?i)((?:textures[\\/])?[^\s]+\.dds)')
BGSM_PATH = re.compile(r'(?i)((?:materials[\\/])?[^\s]+\.bgsm)')
FO4_DEFAULT_LAND_LTEX = '000AB07D'  # LandscapeCommonWealthDefault01, also used by 000AB07E.


def _call(pipe, caller, command, args, label):
    return caller(pipe, command, args, label)


def _children(caller, pipe, form_id, file_name, path=''):
    try:
        reply = _call(pipe, caller, 'elements.children',
                      {'file': file_name, 'formId': form_id, 'path': path},
                      'children of %s' % form_id)
    except Exception as error:
        # One unreadable record must not abort the whole frame: the page table already
        # carries an unresolved status for missing texture declarations, so a record the
        # session cannot resolve degrades to "no texture declared" instead, and the count
        # of such records stays visible in the page table.
        if 'record_not_found' in str(error):
            return []
        raise
    return reply.get('children') or []


def _element_value(children, prefix):
    for row in children:
        obj = row.get('object') or {}
        name = str(obj.get('name') or '')
        if name.startswith(prefix):
            return str(obj.get('value') or ''), obj
    return '', {}


BGSM_DDS = re.compile(rb'(?i)([\x20-\x7e]{3,200}?\.dds)')


def _bgsm_dds_paths(path):
    """Every DDS path a local BGSM declares, in file order (diffuse, normal, specular, ...)."""
    try:
        blob = Path(path).read_bytes()
    except OSError:
        return []
    out = []
    for match in BGSM_DDS.finditer(blob):
        value = match.group(1).decode('ascii', 'replace').replace(chr(92), '/').lower()
        if not value.startswith('textures/'):
            value = 'textures/' + value
        out.append(value)
    return out


def bgsm_diffuse(path):
    """Slot-0 diffuse of a local BGSM: the first DDS path the material declares."""
    paths = _bgsm_dds_paths(path)
    return paths[0] if paths else ''


def bgsm_normal(path):
    """The BGSM normal map: the DDS whose name ends `_n.dds`, else the second declared path."""
    paths = _bgsm_dds_paths(path)
    for value in paths:
        if value.endswith('_n.dds'):
            return value
    return paths[1] if len(paths) > 1 else ''



BGSM_DDS_FALLBACK = None
DDS_MAGIC = b'DDS '
DDS_HEADER = 128
DDS_DX10 = 20


def _dds_block_bytes(fourcc, dxgi):
    if dxgi is not None:
        if dxgi in (70, 71, 72):
            return 8
        if dxgi in (73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 94, 95, 96, 97, 98, 99):
            return 16
        return 4
    if fourcc == b'DXT1':
        return 8
    if fourcc in (b'DXT2', b'DXT3', b'DXT4', b'DXT5', b'ATI2'):
        return 16
    return 0


def _dds_expected(width, height, mips, fourcc, dxgi, rgb_bits):
    total = 0
    for level in range(max(1, mips)):
        w = max(1, width >> level)
        h = max(1, height >> level)
        block = _dds_block_bytes(fourcc, dxgi)
        if block:
            total += max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * block
        else:
            total += w * h * max(1, rgb_bits // 8)
    if dxgi is not None:
        total += DDS_DX10
    return total


def _dds_level_bytes(width, height, level, fourcc, dxgi, rgb_bits):
    w = max(1, width >> level)
    h = max(1, height >> level)
    block = _dds_block_bytes(fourcc, dxgi)
    if block:
        return max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * block
    return w * h * max(1, rgb_bits // 8)


def _dds_chain(width, height, fourcc, dxgi, rgb_bits):
    """Sizes of every level of the full chain, base included, down to 1x1."""
    levels = []
    level = 0
    while True:
        size = _dds_level_bytes(width, height, level, fourcc, dxgi, rgb_bits)
        levels.append(size)
        if max(1, width >> level) == 1 and max(1, height >> level) == 1:
            break
        level += 1
    return levels


def normalise_dds(path):
    """Declare the full mip chain in a Bethesda DDS so Godot uploads it with mipmaps.

    Godot validates the payload for `dwMipMapCount` levels of the *full* chain and reports
    `get_mipmap_count() == count - 1`; Bethesda writes the authored (usually one level short)
    count, so the header is raised to the full chain length and a short payload is padded by
    repeating the smallest stored level. Returns the patched path, or the original when it
    already declares the full chain.
    """
    import os
    import struct
    path = os.fspath(path)
    raw = Path(path).read_bytes()
    if not raw.startswith(DDS_MAGIC) or len(raw) < DDS_HEADER:
        return path
    height, width = struct.unpack_from('<II', raw, 12)
    mip_count = struct.unpack_from('<I', raw, 28)[0]
    fourcc = raw[84:88]
    rgb_bits = struct.unpack_from('<I', raw, 88)[0]
    dxgi = None
    if fourcc == b'DX10' and len(raw) >= DDS_HEADER + DDS_DX10:
        dxgi = struct.unpack_from('<I', raw, DDS_HEADER)[0]
    head = DDS_HEADER + (DDS_DX10 if dxgi is not None else 0)
    payload = raw[head:]
    chain = _dds_chain(width, height, fourcc, dxgi, rgb_bits)
    want = sum(chain)
    if mip_count == len(chain) and len(payload) >= want:
        return path
    body = bytearray(payload[:want])
    if len(body) < want:
        smallest = chain[-1] or 1
        tail = payload[len(payload) - smallest:] if len(payload) >= smallest else bytes(payload)
        while len(body) < want:
            chunk = tail[:want - len(body)]
            if not chunk:
                chunk = bytes(want - len(body))
            body += chunk
    patched = bytearray(raw[:head]) + body
    struct.pack_into('<I', patched, 28, len(chain))
    target = path[:-4] + '.fullmips.dds'
    with open(target, 'wb') as handle:
        handle.write(patched)
    return target


def ltex_texture_set(caller, pipe, file_name, ltex_form):
    """Return the TXST form id named by an LTEX record's TNAM."""
    children = _children(caller, pipe, ltex_form, file_name)
    value, obj = _element_value(children, 'TNAM')
    if not value:
        # Some games label the subrecord differently; accept any child that names a TXST.
        for row in children:
            candidate = str((row.get('object') or {}).get('value') or '')
            if TXST_REF.search(candidate):
                value = candidate
                break
    match = TXST_REF.search(value)
    return match.group(1).upper() if match else ''


def _row_text(obj):
    """A subrecord's texture path can live in value (TX00) or in summary (RGB/A struct)."""
    for key in ('value', 'summary'):
        text = str(obj.get(key) or '')
        if DDS_PATH.search(text) or BGSM_PATH.search(text):
            return text
    return ''


def txst_diffuse(caller, pipe, file_name, txst_form):
    """Return the texture/material path a texture set declares for its diffuse slot."""
    children = _children(caller, pipe, txst_form, file_name)
    rows = [(str((row.get('object') or {}).get('name') or ''), row.get('object') or {})
            for row in children]
    # Direct diffuse slots first: TES5 `TX00 - Diffuse`, FO4 `Textures (RGB/A)`.
    for name, obj in rows:
        if name.startswith('TX00') or name.startswith('Textures'):
            text = _row_text(obj)
            if text:
                return text
    # FO4 landscape material: MNAM names a BGSM whose slot-0 diffuse is the real page.
    for name, obj in rows:
        if name.startswith('MNAM'):
            text = _row_text(obj)
            if text:
                return text
    for name, obj in rows:
        text = _row_text(obj)
        if text:
            return text
    return ''



def txst_normal(caller, pipe, file_name, txst_form):
    """Return a texture set's normal map (`TX01 - Normal`, or any `_n.dds` slot)."""
    children = _children(caller, pipe, txst_form, file_name)
    rows = [(str((row.get('object') or {}).get('name') or ''), row.get('object') or {})
            for row in children]
    for name, obj in rows:
        if name.startswith('TX01'):
            text = _row_text(obj)
            if text:
                return text
    for name, obj in rows:
        text = _row_text(obj)
        if text.endswith('_n.dds'):
            return text
    return ''


def normalize_texture(value):
    text = DDS_PATH.search(value) or BGSM_PATH.search(value)
    if not text:
        return ''
    path = text.group(1).replace('\\', '/').lower()
    if path.endswith('.dds') and not path.startswith('textures/'):
        path = 'textures/' + path
    if path.endswith('.bgsm') and not path.startswith('materials/'):
        path = 'materials/' + path
    return path


def canonicalize_land_textures(document):
    """Key both the pinned LAND and the page cache by the resolved load-order ID.

    xEdit's texture.formId is file-local. Different LAND overrides can reuse it for
    unrelated LTEX records. A null canonical link must not pick up a namesake.
    """
    for cell in document.get('cells', []):
        for layer in cell.get('layers', []):
            texture = layer.get('texture') or {}
            if 'canonicalFormId' in texture:
                texture.setdefault('fileFormId', texture.get('formId'))
                texture['formId'] = str(texture['canonicalFormId'] or '').upper()


def _winning_texture_set(caller, pipe, slots, txst):
    owner = slots.get(owner_slot(txst, slots))
    if not owner:
        return None
    try:
        result = _call(pipe, caller, 'records.winning_override', {'file': owner, 'formId': txst},
                       'texture set %s' % txst)
    except Exception as error:
        if 'record_not_found' in str(error):
            return None
        raise
    record, locator = result['object'], result['locator']
    if record.get('signature') != 'TXST' or record.get('isDeleted') or locator.get('formId') != txst:
        return None
    return locator.get('file')


def collect_ltex_ids(document):
    ids = []
    for cell in document.get('cells', []):
        for layer in cell.get('layers', []):
            texture = layer.get('texture') or {}
            form_id = str(texture.get('formId') or '').upper()
            if form_id and form_id not in ids:
                ids.append(form_id)
    if str((document.get('worldspace') or {}).get('file', '')).lower() == 'fallout4.esm':
        # A cell can lack BTXT in one or more quadrants. Resolve the game's default even
        # when it is not named by any ATXT in the requested cells.
        missing_base = any({layer.get('quadrant') for layer in cell.get('layers', [])
                            if layer.get('kind') == 'base'} != {0, 1, 2, 3}
                           for cell in document.get('cells', []))
        if missing_base and FO4_DEFAULT_LAND_LTEX not in ids:
            ids.append(FO4_DEFAULT_LAND_LTEX)
    return ids


def page_name(ltex_id, editor_id):
    stem = (editor_id or ltex_id).lower()
    return 'ltex_' + stem


def resolve_pages(*, caller, pipe, file_name, document, extract, assets_root):
    """Resolve every LTEX in the document.

    `caller(pipe, command, args, label)` is the worker's xEdit call helper and
    `extract(logical_path)` materialises one DDS into `assets_root` and returns its absolute
    path (or None). The return value is the pinned page table the job config carries.
    """
    pages = {}
    resolved = {}
    linked = (document.get('grass') or {}).get('ltex') or {}
    slots = None
    winners = {}
    for ltex_id in collect_ltex_ids(document):
        editor = ''
        for cell in document.get('cells', []):
            for layer in cell.get('layers', []):
                texture = layer.get('texture') or {}
                if str(texture.get('formId') or '').upper() == ltex_id:
                    editor = str(texture.get('editorId') or '')
                    break
            if editor:
                break
        # includeGrass supplies the winning LTEX even when grass drawing is off.
        # Its TNAM is a separate link; the TXST may itself have an override.
        link = linked.get(ltex_id)
        ltex_file = file_name
        if link is not None:
            ltex_file = link.get('sourceFile') if link.get('status') == 'resolved' else None
            if not ltex_file:
                pages[ltex_id] = dict(ltex=ltex_id, editorId=editor, status='unresolved LTEX')
                continue
        txst = ltex_texture_set(caller, pipe, ltex_file, ltex_id)
        txst_file = file_name
        if txst and link is not None:
            if slots is None:
                slots = file_slots(_call(pipe, caller, 'files.list', {}, 'texture slots')['files'])
            if txst not in winners:
                winners[txst] = _winning_texture_set(caller, pipe, slots, txst)
            txst_file = winners[txst]
        value = txst_diffuse(caller, pipe, txst_file, txst) if txst and txst_file else ''
        logical = normalize_texture(value)
        row = {'ltex': ltex_id, 'editorId': editor, 'txst': txst, 'slot': value, 'logical': logical}
        if link is not None:
            row.update(ltex_file=ltex_file, txst_file=txst_file if txst else None)
        if not logical:
            row['status'] = 'no texture declared'
            pages[ltex_id] = row
            continue
        material_path = ''
        if logical.endswith('.bgsm'):
            material_path = extract(logical)
            diffuse = bgsm_diffuse(material_path) if material_path else ''
            if not diffuse:
                row['status'] = 'bgsm slot; material unreadable'
                pages[ltex_id] = row
                continue
            row['bgsm'] = logical
            logical = diffuse
        if logical in resolved:
            page = resolved[logical]
            pages[ltex_id] = dict(row, status='resolved', **page)
            continue
        path = extract(logical)
        if not path:
            row['status'] = 'archive has no such texture'
            pages[ltex_id] = row
            continue
        path = normalise_dds(path)
        raw = Path(path).read_bytes()
        page = {'page': page_name(ltex_id, editor), 'path': path, 'bytes': len(raw),
                'sha256': hashlib.sha256(raw).hexdigest(), 'logical': logical}
        # Normal map: TES5 TXST `TX01`, or the FO4 BGSM's `_n.dds` slot (BGSM strings are
        # ordered diffuse, normal, specular).
        normal_value = txst_normal(caller, pipe, txst_file, txst) if txst else ''
        normal_logical = normalize_texture(normal_value) if normal_value else ''
        if not normal_logical and row.get('bgsm') and material_path:
            normal_logical = bgsm_normal(material_path)
        if normal_logical:
            normal_source = extract(normal_logical)
            if normal_source:
                normal_path = normalise_dds(normal_source)
                normal_blob = Path(normal_path).read_bytes()
                page['normal_logical'] = normal_logical
                page['normal_page'] = str(page['page']) + '_n'
                page['normal_path'] = normal_path
                page['normal_bytes'] = len(normal_blob)
                page['normal_sha256'] = hashlib.sha256(normal_blob).hexdigest()
        resolved[logical] = page
        pages[ltex_id] = dict(row, status='resolved', **page)
    return {'schema': 'bgs-scene-terrain-pages/v1', 'pages': pages}
