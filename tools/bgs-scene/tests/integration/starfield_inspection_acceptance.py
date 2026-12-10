"""CPU-only native CLI acceptance; explicit files, no discovery or asset copies.

Reuse the existing hidden, file-backed, bounded Job/NEW_PROCESS observer. Raw
oracles are read only AFTER the CLI returns; they never become native inputs.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import traceback
import uuid

import cli_acceptance as shared

QUERY = 'materials/tests/native.mat'
ASSET_GAMES = ['fallout4', 'skyrim-se-classic', 'skyrim-ng']


def digest(path):
    h = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            h.update(block)
    return h.hexdigest()


def tiny_cdb():
    """Raw BETH4 control matching the module's public fixture, not its output."""
    strings = bytearray(); refs = {}; declarations = []; body = []
    def ref(name):
        if name not in refs:
            refs[name] = len(strings); strings.extend(name.encode('utf-8') + b'\0')
        return refs[name]
    def cls(name, fields):
        r = ref(name)
        payload = struct.pack('<IIHH', r, 1, 0, len(fields))
        for field, kind in fields:
            payload += struct.pack('<IIHH', ref(field), kind, 777, 999)
        declarations.append((b'CLAS', payload))
        return r
    prefix = 'BSComponentDB2::DBFileIndex::'
    obj, comp, edge = [prefix + x for x in ('ObjectInfo', 'ComponentInfo', 'EdgeInfo')]
    cls(obj, [('f', 0xffffff0d)] * 4)
    cls(comp, [('f', 0xffffff0d), ('g', 0xffffff0d)])
    cls(edge, [('f', 0xffffff0d), ('g', 0xffffff0d), ('h', 0xffffff0b), ('i', 0xffffff0b)])
    name_ref = cls('BSComponentDB::CTName', [('Name', 0xffffff02)])
    def crc(text):
        h = 0
        for c in text.encode('ascii'):
            h ^= c
            for _ in range(8):
                h = (h >> 1) ^ (0xedb88320 if h & 1 else 0)
        return h
    directory, filename = QUERY.replace('/', '\\').rsplit('\\', 1)
    stem, ext = filename.rsplit('.', 1)
    identity = (crc(stem), int.from_bytes(ext.encode().ljust(4, b'\0'), 'little'), crc(directory))
    rows = struct.pack('<IIIIIB', 0x7ea3660c, 0x0074616d, 0x1d95562f, 1, 0, 1)
    rows += struct.pack('<IIIIIB', *identity, 2, 1, 1)
    body.append((b'LIST', struct.pack('<II', ref(obj), 2) + rows))
    body.append((b'LIST', struct.pack('<IIII', ref(comp), 1, 2, 0)))
    body.append((b'OBJT', struct.pack('<IH', name_ref, 4) + b'test'))
    chunks = [(b'BETH', struct.pack('<II', 4, 3 + len(declarations) + len(body))),
              (b'STRT', bytes(strings)), (b'TYPE', struct.pack('<I', len(declarations))),
              *declarations, *body]
    return b''.join(tag + struct.pack('<I', len(payload)) + payload for tag, payload in chunks)


def tiny_mesh():
    # Static v2 triangle: three positions, UV1, packed normal/tangent; no weights.
    raw = struct.pack('<II3HfII', 2, 3, 0, 1, 2, 1., 0, 3)
    raw += struct.pack('<9h', 0, 0, 0, 32767, 0, 0, 0, 32767, 0)
    raw += struct.pack('<I6H', 3, 0, 0, 0x3c00, 0, 0, 0x3c00)
    raw += struct.pack('<II', 0, 0)
    raw += struct.pack('<I3II3I', 3, 0, 0, 0, 3, 0, 0, 0)
    return raw + struct.pack('<IIII', 0, 0, 0, 0)


def cpu_audit(data, exe):
    assert data['graphics_device_created'] is False
    audit = data['native_process']
    assert audit['graphics_device_created'] is False and audit['own_top_level_windows'] == 0
    assert audit['image_sha256'] == digest(exe)
    assert Path(audit['image']).resolve() == Path(exe).resolve()
    modules = audit['modules']; assert modules
    system = Path(os.environ['SystemRoot']).resolve()
    for module in modules:
        path = Path(module['path']).resolve()
        assert module['sha256'] == digest(path)
        assert path == Path(exe).resolve() or path.is_relative_to(system), ('non-system runtime module', path)
        assert not any(x in path.name.lower() for x in ('python', 'nifskope', 'creationkit', 'sfse'))
        assert path.name.lower() != 'd3d10warp.dll', 'CPU command loaded WARP'
    return audit


def roster(data):
    shared.capability_assertions(data)
    assert data['commands'] == ['capabilities', 'help', 'inspect', 'render-asset', 'inspect-material', 'inspect-mesh',
                                'inspect-geometry', 'render-geometry', 'inspect-membership', 'inspect-diagnostic-scene', 'render-diagnostic-scene',
                                'inspect-lit-geometry', 'render-lit-geometry', 'inspect-lit-object', 'render-lit-object',
                                'inspect-lit-scene', 'render-lit-scene']
    support = data['command_game_support']
    assert support == {'inspect': ASSET_GAMES, 'render-asset': ASSET_GAMES,
                       'inspect-material': ['starfield'], 'inspect-mesh': ['starfield'],
                       'inspect-geometry': ['starfield'], 'render-geometry': ['starfield'],
                       'inspect-membership': ['starfield'], 'inspect-diagnostic-scene': ['starfield'], 'render-diagnostic-scene': ['starfield'],
                       'inspect-lit-geometry': ['starfield'], 'render-lit-geometry': ['starfield'],
                        'inspect-lit-object': ['starfield'], 'render-lit-object': ['starfield'],
                        'inspect-lit-scene': ['starfield'], 'render-lit-scene': ['starfield']}
    assert data['games'] == ASSET_GAMES and data['planned_games'] == ['starfield']
    assert data['selected_geometry_games'] == ['starfield']
    selected = data['selected_geometry']
    assert selected['preview_expression'] == 'checked-reference-base-map-v1'
    assert selected['scene_scope'] == 'selected-geometry-only' and selected['whole_weapon_claim'] is False


def json_flag_assertions(command, doc):
    """Legacy --json is idempotent; only the two new CPU commands reject it."""
    assert doc['command'] == command and doc['tool'] == 'bgs-scene'
    if command in ('capabilities', 'help'):
        assert doc['ok'] and doc['error'] is None
    elif command in ('inspect', 'render-asset'):
        # Deliberately unsupported game is a CPU-only parse-completion witness:
        # reject the GAME after accepting repeated --json, before opening assets.
        assert not doc['ok'] and doc['data'] is None
        assert doc['error']['code'] == 'unsupported_game'
        assert doc['error']['context']['game'] == 'json-parse-probe'
    else:
        assert command in ('inspect-material', 'inspect-mesh')
        assert not doc['ok'] and doc['data'] is None
        assert doc['error']['code'] == 'invalid_arguments'
        assert doc['error']['message'] == 'Duplicate argument'
        assert doc['error']['context']['argument'] == '--json'


def json_flag_acceptance(runner, legacy_only=False):
    cases = [('capabilities', ['capabilities', '--json', '--json'], None),
             ('help', ['help', '--json', '--json'], None)]
    cases += [(name, [name, '--game', 'json-parse-probe', '--json', '--json'], 'unsupported_game')
              for name in ('inspect', 'render-asset')]
    if not legacy_only:
        cases += [(name, [name, '--json', '--json'], 'invalid_arguments')
                  for name in ('inspect-material', 'inspect-mesh')]
    for command, args, error in cases:
        label = 'repeat-json-' + command
        runner.call(label, args, error=error)
        doc = json.loads((runner.work / (label + '.stdout.json')).read_text(encoding='utf-8'))
        json_flag_assertions(command, doc)
    return {'ok': True, 'legacy_repeat_json_calls': 4,
            'new_repeat_json_calls': 0 if legacy_only else 2}


def acceptance(runner, cdb=None, material=None, mesh=None, red=False):
    work = runner.work
    if red:
        for name, args in [('material', ['inspect-material', '--game', 'starfield', '--cdb', cdb, '--material', material]),
                           ('mesh', ['inspect-mesh', '--game', 'starfield', '--mesh', mesh])]:
            doc = runner.call('red-' + name, args, error='invalid_arguments')
            assert doc['error']['message'] == 'Unknown command'
        return {'meaningful_red': 'old CLI rejects both unimplemented command names', 'calls': 2}

    json_flag_acceptance(runner)
    caps = runner.call('caps', ['caps', '--json']); roster(caps)
    help_data = runner.call('help', ['help'])
    assert help_data['games'] == ASSET_GAMES and help_data['command_game_support'] == caps['command_game_support']
    assert any(x.startswith('inspect-material --game starfield ') for x in help_data['usage'])
    assert any(x.startswith('inspect-mesh --game starfield ') for x in help_data['usage'])
    assert help_data['graphics_device_created'] is False
    inputs = work / 'inputs'; inputs.mkdir()
    # Only tiny controls enter the Unicode physical-input directory.
    unicode_inputs = inputs / '原生-é'; unicode_inputs.mkdir()
    control_cdb = unicode_inputs / 'tiny.cdb'; control_cdb.write_bytes(tiny_cdb())
    control_mesh = unicode_inputs / 'tiny.mesh'; control_mesh.write_bytes(tiny_mesh())
    frozen = {str(p): digest(p) for p in (control_cdb, control_mesh)}
    if cdb is not None:
        frozen.update({str(p): digest(p) for p in (cdb, mesh)})
    def unchanged():
        assert all(digest(p) == h for p, h in frozen.items()), 'source input mutated'
    checkpoints = []
    def call(label, args, **kw):
        unchanged()
        before = sorted(p.name for p in inputs.iterdir())
        try:
            return runner.call(label, args, **kw)
        finally:
            unchanged()
            assert before == sorted(p.name for p in inputs.iterdir())
            checkpoints.append(label); shared.save(work / 'input-checkpoints.json', checkpoints)
    def material_args(path=control_cdb, query=QUERY):
        return ['inspect-material', '--game', 'starfield', '--cdb', path, '--material', query]
    def mesh_args(path=control_mesh):
        return ['inspect-mesh', '--game', 'starfield', '--mesh', path]
    for label, args, source in [('tiny-material', material_args(), control_cdb), ('tiny-mesh', mesh_args(), control_mesh)]:
        data = call(label, args); cpu_audit(data, runner.exe)
        result = data['inspection']; assert result['source']['sha256'] == digest(source)
        if label == 'tiny-material':
            assert result['selection']['target_db_id'] == 2 and result['selection']['effective_nonnull_leaf_count'] == 1
            assert result['objects'][-1]['components'][0]['value']['fields'][0]['value']['value'] == 'test'
        else:
            assert result['counts'] == {'vertices': 3, 'indices': 3, 'triangles': 1}
            assert result['positions'] == [[0, 0, 0], [1, 0, 0], [0, 1, 0]]
            assert result['uvs'] == [[0, 0], [1, 0], [0, 1]] and result['indices'] == [0, 1, 2]
    for command, valid in [('material', material_args()), ('mesh', mesh_args())]:
        for label, args in [('missing', [valid[0]]), ('missing-value', [valid[0], '--game']),
                            ('unknown', valid + ['--bogus', 'x']), ('duplicate', valid + ['--game', 'starfield']),
                            ('duplicate-json', valid + ['--json', '--json']),
                            ('irrelevant', valid + (['--mesh', control_mesh] if command == 'material' else ['--cdb', control_cdb])),
                            ('root', valid + ['--root', inputs]), ('out', valid + ['--out', inputs / 'forbidden'])]:
            call(command + '-' + label, args, error='invalid_arguments')
        # Required input flag removed while game remains valid.
        call(command + '-required', valid[:3], error='invalid_arguments')
        call(command + '-missing-game', [valid[0], *valid[3:]], error='invalid_arguments')
        for game in [*ASSET_GAMES, 'unknown']:
            call(command + '-game-' + game, [valid[0], '--game', game, *valid[3:]], error='unsupported_game')
    assert not (inputs / 'forbidden').exists()
    call('material-missing-query', material_args()[:-2], error='invalid_arguments')
    for command in ('caps', 'help'):
        call(command + '-reject-mesh', [command, '--mesh', control_mesh], error='invalid_arguments')
    for name in ('inspect', 'render-asset'):
        for flag in ('--mesh', '--cdb', '--material'):
            call(name + '-reject-' + flag[2:], [name, flag, 'unused'], error='invalid_arguments')
        call(name + '-starfield', [name, '--game', 'starfield', '--root', inputs, '--input', 'unused.nif'], error='unsupported_game')
    for label, query in [('traversal', '../x.mat'), ('absolute', '/materials/x.mat'),
                         ('ads', 'materials/x:stream.mat'), ('not-material', 'textures/a.dds')]:
        call(label, material_args(query=query), error='unsafe_path')
    call('not-found', material_args(query='materials/tests/absent.mat'), error='material_not_found')
    call('missing-cdb', material_args(inputs / 'missing.cdb'), error='missing_asset')
    call('missing-mesh', mesh_args(inputs / 'missing.mesh'), error='missing_asset')
    def bad(label, raw, args, code):
        path = inputs / label; path.write_bytes(raw)
        before = digest(path)
        call(label, args(path), error=code)
        assert digest(path) == before
    cdb_raw = tiny_cdb(); mesh_raw = tiny_mesh()
    wrong = bytearray(cdb_raw); struct.pack_into('<I', wrong, 8, 5)
    bad('cdb-version', wrong, material_args, 'unsupported_cdb_version')
    bad('cdb-truncated', cdb_raw[:-1], material_args, 'malformed_cdb')
    bad('cdb-header', b'NOPE' + cdb_raw[4:], material_args, 'malformed_cdb')
    for label, offset, value, code in [('mesh-version', 0, 3, 'unsupported_version'),
                                      ('mesh-count', 4, 4, 'malformed_input'),
                                      ('mesh-weights', 18, 1, 'unsupported_weights')]:
        raw = bytearray(mesh_raw); struct.pack_into('<I', raw, offset, value)
        bad(label, raw, mesh_args, code)
    raw = bytearray(mesh_raw); struct.pack_into('<H', raw, 8, 3)
    bad('mesh-index', raw, mesh_args, 'index_out_of_range')
    bad('mesh-truncated', mesh_raw[:-1], mesh_args, 'malformed_input')
    # NTFS junction in a completely owned directory; no privileged symlink,
    # hardlink, global setting or system binary is needed. The core suite also
    # tests this path guard. This runner records refusal via real CLI below.
    import ctypes
    junction = inputs / 'reparse'; junction.mkdir()
    handle = ctypes.windll.kernel32.CreateFileW
    handle.argtypes = [ctypes.c_wchar_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p]
    handle.restype = ctypes.c_void_p
    h = handle(str(junction), 0x40000000, 0, None, 3, 0x02200000, None)
    assert h not in (None, ctypes.c_void_p(-1).value)
    target = ('\\??\\' + str(unicode_inputs)).encode('utf-16-le')
    display = str(unicode_inputs).encode('utf-16-le')
    payload = struct.pack('<HHHH', 0, len(target), len(target) + 2, len(display)) + target + b'\0\0' + display + b'\0\0'
    buffer = struct.pack('<IHH', 0xa0000003, len(payload), 0) + payload
    returned = ctypes.c_uint32()
    device_io = ctypes.windll.kernel32.DeviceIoControl
    device_io.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.c_void_p, ctypes.c_uint32, ctypes.c_void_p, ctypes.c_uint32, ctypes.POINTER(ctypes.c_uint32), ctypes.c_void_p]
    close = ctypes.windll.kernel32.CloseHandle; close.argtypes = [ctypes.c_void_p]
    try:
        assert device_io(h, 0x900a4, buffer, len(buffer), None, 0, ctypes.byref(returned), None)
    finally:
        close(h)
    try:
        call('reparse-cdb', material_args(junction / control_cdb.name), error='unsafe_path')
        call('reparse-mesh', mesh_args(junction / control_mesh.name), error='unsafe_path')
    finally:
        junction.rmdir()  # Remove only this owned junction, never its target.
    actual = {}
    if cdb is not None:
        for name, args, source in [('material', material_args(cdb, material), cdb), ('mesh', mesh_args(mesh), mesh)]:
            data = call('actual-' + name, args); cpu_audit(data, runner.exe)
            assert data['inspection']['source']['sha256'] == digest(source)
            actual[name] = str(work / ('actual-' + name + '.stdout.json'))
    relocated = work / 'exe-原生-é'; relocated.mkdir()
    exe = relocated / runner.exe.name; shutil.copyfile(runner.exe, exe)
    env = dict(runner.env, PATH=str(Path(os.environ['SystemRoot']) / 'System32'))
    for name, args in [('material', material_args(cdb or control_cdb, material or QUERY)), ('mesh', mesh_args(mesh or control_mesh))]:
        data = call('relocated-' + name, args, exe=exe, env=env); cpu_audit(data, exe)
        if cdb is not None:
            original = json.loads(Path(actual[name]).read_text(encoding='utf-8'))['data']['inspection']
            assert data['inspection'] == original
    unchanged()
    assert all(r['lifecycle_identity_complete'] and r['job_active_process_zero_observed'] and
               r['final_accounting']['active_processes'] == 0 for r in runner.records)
    return {'ok': True, 'calls': len(runner.records), 'actual': actual, 'source_hashes': frozen,
            'graphics_device_created': False, 'new_starfield_frames': 0}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--exe', required=True, type=Path)
    parser.add_argument('--work-root', required=True, type=Path)
    parser.add_argument('--cdb', type=Path); parser.add_argument('--mesh', type=Path)
    parser.add_argument('--material'); parser.add_argument('--red-commands', action='store_true')
    parser.add_argument('--legacy-json-only', action='store_true')
    args = parser.parse_args()
    assert os.name == 'nt', 'Windows required before filesystem effects'
    assert args.work_root.is_dir() and args.exe.is_file()
    assert all((args.cdb, args.mesh, args.material)) or not any((args.cdb, args.mesh, args.material))
    work = args.work_root / ('sf-' + uuid.uuid4().hex); work.mkdir()
    roots = {work.anchor, Path(os.environ['SystemRoot']).anchor}
    entries = lambda: {r: sorted(p.name for p in Path(r).iterdir()) for r in roots}
    before = entries(); shared.save(work / 'drive-root-before.json', before)
    runner = shared.Runner(work, args.exe.resolve())
    try:
        result = json_flag_acceptance(runner, legacy_only=True) if args.legacy_json_only else \
            acceptance(runner, args.cdb, args.material, args.mesh, args.red_commands)
        result.update(work=str(work), drive_root_unchanged=entries() == before)
        assert result['drive_root_unchanged']
        shared.save(work / 'verification.json', result)
        print(json.dumps(result, ensure_ascii=True))
    except BaseException:
        shared.save(work / 'failure.json', {'traceback': traceback.format_exc()})
        raise
    finally:
        shared.save(work / 'drive-root-after.json', entries())


if __name__ == '__main__':
    main()
