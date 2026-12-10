"""Selected-preview root wiring checks, not independent pixel acceptance.

The unchanged CLI Runner owns hidden/file-backed/finite Job lifecycle evidence.
Raw fixture/CDB paths are caller supplied. No fixture, decoder or game discovery.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import uuid

import cli_acceptance as shared

ASSET_GAMES = ['fallout4', 'skyrim-se-classic', 'skyrim-ng']
COMMANDS = ['capabilities', 'help', 'inspect', 'render-asset', 'inspect-material', 'inspect-mesh',
            'inspect-geometry', 'render-geometry', 'inspect-membership', 'inspect-diagnostic-scene', 'render-diagnostic-scene',
            'inspect-lit-geometry', 'render-lit-geometry', 'inspect-lit-object', 'render-lit-object',
            'inspect-lit-scene', 'render-lit-scene']


def digest(path):
    h = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''): h.update(block)
    return h.hexdigest()


def capabilities(data):
    assert data['commands'] == COMMANDS
    assert data['games'] == ASSET_GAMES and data['planned_games'] == ['starfield']
    assert data['selected_geometry_games'] == ['starfield']
    expected = {name: ASSET_GAMES for name in ('inspect', 'render-asset')}
    expected.update({name: ['starfield'] for name in COMMANDS[4:]})
    assert data['command_game_support'] == expected
    assert data['selected_geometry']['preview_expression'] == 'checked-reference-base-map-v1'
    assert data['selected_geometry']['scene_scope'] == 'selected-geometry-only'
    assert data['selected_geometry']['whole_weapon_claim'] is False
    assert data['graphics_device_created'] is False


def negative_calls(runner):
    capabilities(runner.call('caps', ['capabilities', '--json', '--json']))
    help_data = runner.call('help', ['help', '--json', '--json'])
    assert help_data['games'] == ASSET_GAMES and help_data['selected_geometry_games'] == ['starfield']
    for name in ('inspect-geometry', 'render-geometry'):
        assert any(s.startswith(name + ' --game starfield ') for s in help_data['usage'])
        # All these failures precede provider IO, device creation and output.
        valid = [name, '--game', 'starfield', '--root', 'unopened-root', '--input', 'meshes/control.nif',
                 '--cdb', 'unopened.cdb', '--geometry-block', '0']
        for label, args in [('missing-selection', valid[:-2]), ('bad-selection', valid[:-1] + ['-1']),
                            ('overflow-selection', valid[:-1] + ['4294967296']),
                            ('fraction-selection', valid[:-1] + ['1.5']),
                            ('slot-range', valid + ['--mesh-slot', '4']),
                            ('duplicate-value', valid + ['--geometry-block', '1']),
                            ('duplicate-json', valid + ['--json', '--json']),
                            ('no-override-material', valid + ['--material', 'materials/override.mat']),
                            ('no-override-mesh', valid + ['--mesh', 'override.mesh'])]:
            runner.call(name + '-' + label, args, error='invalid_arguments')
        runner.call(name + '-wrong-game', [name, '--game', 'fallout4'], error='unsupported_game')
    runner.call('inspection-no-out', ['inspect-geometry', '--out', 'forbidden'], error='invalid_arguments')
    runner.call('render-no-hardware', ['render-geometry', '--game', 'starfield', '--root', 'unopened-root',
        '--input', 'meshes/control.nif', '--cdb', 'unopened.cdb', '--geometry-block', '0',
        '--out', 'forbidden', '--device', 'hardware'], error='unsupported_feature')
    for name in ('inspect', 'render-asset', 'inspect-material', 'inspect-mesh'):
        runner.call(name + '-no-selection-flag', [name, '--geometry-block', '0'], error='invalid_arguments')
    # Preserve legacy idempotent JSON and old new-CPU strict JSON semantics.
    for name in ('inspect', 'render-asset'):
        runner.call(name + '-legacy-json', [name, '--game', 'json-probe', '--json', '--json'], error='unsupported_game')
    for name in ('inspect-material', 'inspect-mesh'):
        doc = runner.call(name + '-strict-json', [name, '--json', '--json'], error='invalid_arguments')
        assert doc['error']['message'] == 'Duplicate argument'


def inspect_selected(runner, fixture, logical, cdb, block, slot):
    args = ['inspect-geometry', '--game', 'starfield', '--root', fixture, '--input', logical,
            '--cdb', cdb, '--geometry-block', str(block), '--mesh-slot', str(slot)]
    data = runner.call('selected-inspect', args)
    assert data['preview_expression'] == 'checked-reference-base-map-v1'
    assert data['scene_scope'] == 'selected-geometry-only' and data['whole_weapon_claim'] is False
    assert data['graphics_device_created'] is False
    audit = data['native_process']; assert audit['own_top_level_windows'] == 0
    assert audit['image_sha256'] == digest(runner.exe) and not audit['graphics_device_created']
    system = Path(os.environ['SystemRoot']).resolve()
    for entry in audit['modules']:
        p = Path(entry['path']).resolve()
        assert p == runner.exe.resolve() or p.is_relative_to(system)
        assert p.name.lower() != 'd3d10warp.dll' and entry['sha256'] == digest(p)
    asset = data['asset']; assert asset['game'] == 'starfield' and asset['surface_count'] == 1
    meta = asset['metadata']; assert meta['scene_scope'] == 'selected-geometry-only' and not meta['whole_weapon_claim']
    binding = meta['binding']; assert binding['geometry_block'] == block and binding['mesh_slot'] == slot
    assert binding['static_lighting_property']
    surface = asset['surfaces'][0]; assert surface['block_index'] == block
    assert surface['world_matrix'] == binding['nif_root_transform']
    assert len(asset['required_files']) == 4
    sources = asset['required_files']
    assert Path(sources[0]['physical_path']).resolve() == (fixture / logical).resolve()
    assert Path(sources[2]['physical_path']).resolve() == cdb.resolve()
    for source in sources:
        p = Path(source['physical_path']); assert source['size'] == p.stat().st_size and source['sha256'] == digest(p)
    selected = binding['mesh_slots'][slot]
    assert selected['vertex_count'] == surface['vertex_count'] == len(surface['positions']) == len(surface['uvs'])
    assert selected['index_count'] == len(surface['indices']) == surface['triangle_count'] * 3
    assert surface['material']['source']['sha256'] == digest(cdb)
    proof = meta['base_map_projection']; assert proof['diffuse_binding_verified']
    assert proof['bound_diffuse_source'] == sources[3]
    assert surface['material']['metadata']['diffuse_binding_verified']
    assert surface['diffuse']['source'] == sources[3]
    # Actual DX10-72 dependency: independent header and every mip byte range.
    raw = Path(sources[3]['physical_path']).read_bytes()
    assert raw[:4] == b'DDS ' and raw[84:88] == b'DX10'
    assert int.from_bytes(raw[128:132], 'little') == 72
    tex = surface['diffuse']; assert tex['header_bytes'] == 148 and tex['dxgi_format'] == 72 and tex['srgb_tagged']
    assert tex['raw_header_hex'] == raw[:148].hex()
    at = 148
    for mip in tex['mips']:
        assert mip['source_offset'] == at; at += mip['size_bytes']
    assert at == len(raw)
    return {'dependency_sha256': [s['sha256'] for s in sources], 'geometry_block': block, 'mesh_slot': slot,
            'scope': 'root wiring/raw dependency check only; independent geometry/pixel acceptance still required'}


def main():
    p = argparse.ArgumentParser(); p.add_argument('--exe', required=True, type=Path)
    p.add_argument('--work-root', required=True, type=Path); p.add_argument('--old-command-red', action='store_true')
    p.add_argument('--fixture', type=Path); p.add_argument('--input'); p.add_argument('--cdb', type=Path)
    p.add_argument('--geometry-block', type=int); p.add_argument('--mesh-slot', type=int, default=0)
    a = p.parse_args()
    assert os.name == 'nt' and a.exe.is_file() and a.work_root.is_dir()
    work = a.work_root / ('sp-' + uuid.uuid4().hex); work.mkdir()
    roots = {work.anchor, Path(os.environ['SystemRoot']).anchor}
    entries = lambda: {r: sorted(p.name for p in Path(r).iterdir()) for r in roots}
    before = entries(); shared.save(work / 'root-before.json', before)
    runner = shared.Runner(work, a.exe.resolve())
    result = {'ok': False, 'work': str(work), 'rendering_executed': False}
    try:
        if a.old_command_red:
            for name in ('inspect-geometry', 'render-geometry'):
                doc = runner.call('old-' + name, [name], error='invalid_arguments')
                assert doc['error']['message'] == 'Unknown command'
            result['meaningful_red'] = 'two selected command names absent from accepted inspector exe'
        else:
            negative_calls(runner)
            if a.fixture is not None:
                assert a.input and a.cdb and a.geometry_block is not None
                initial = {str(x): digest(x) for x in [a.cdb, *a.fixture.rglob('*')] if x.is_file()}
                result['selected'] = inspect_selected(runner, a.fixture, a.input, a.cdb, a.geometry_block, a.mesh_slot)
                assert all(digest(Path(x)) == sha for x, sha in initial.items())
        assert all(r['lifecycle_identity_complete'] and r['job_active_process_zero_observed'] and
                   r['final_accounting']['active_processes'] == 0 for r in runner.records)
        assert entries() == before
        result.update(ok=True, calls=len(runner.records), drive_roots_unchanged=True)
        shared.save(work / 'verification.json', result); print(json.dumps(result))
    finally:
        shared.save(work / 'root-after.json', entries())


if __name__ == '__main__': main()
