"""Parent-only source staging. Emits a test argv; NEVER starts Godot/native tools.

All writes are exclusive and below a caller-owned case directory. No system temp,
runtime/assets download/copy, directory cleanup, Git or process operations.

The lexical scanner, dependency graph, pin qualification and copy/publish
mechanism live in the product module ``scripts/godot_sources.py``; only the
test-specific suites, fixture edges and Windows filesystem fixtures stay here.
"""
import argparse
import copy
import hashlib
import importlib.util
import json
import os
from pathlib import Path

HERE = Path(__file__).resolve().parent
SHARED_PATH = HERE.parents[1] / 'scripts' / 'godot_sources.py'
if not SHARED_PATH.is_file():
    raise ImportError('shared product staging module missing: ' + str(SHARED_PATH))
_spec = importlib.util.spec_from_file_location('bgs_scene_godot_sources', SHARED_PATH)
if _spec is None or _spec.loader is None:
    raise ImportError('cannot load shared product staging module: ' + str(SHARED_PATH))
sources = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(sources)

PRODUCT_FILES = sources.GODOT_FILES
GDSCRIPT_TEST_FILES = ('tests/godot/package_fixture.gd', 'tests/godot/test_admission.gd',
                      'tests/godot/test_filesystem.gd', 'tests/godot/test_capture_config.gd',
                      'tests/godot/test_control.gd', 'tests/godot/test_session_admission.gd',
                      'tests/godot/test_runtime_contract.gd', 'tests/godot/test_resident_layers.gd',
                      'tests/godot/test_scene_texture_upload.gd', 'tests/godot/test_alpha_reference.gd',
                      'tests/godot/test_emissive.gd', 'tests/godot/test_decal_raster.gd',
                      'tests/godot/test_room_reflections.gd')
# An allowlist, NOT a list to copy. Suites select roots, then only their actual
# dependency closure is acquired. No count assertion and no directory crawl.
SOURCE_FILES = PRODUCT_FILES + GDSCRIPT_TEST_FILES
SUITES = {
    'legacy': 'godot/scene_import.gd',
    'admission': 'tests/godot/test_admission.gd',
    'capture_config': 'tests/godot/test_capture_config.gd',
    'filesystem': 'tests/godot/test_filesystem.gd',
    'control': 'tests/godot/test_control.gd',
    'session_admission': 'tests/godot/test_session_admission.gd',
    'runtime_contract': 'tests/godot/test_runtime_contract.gd',
    'resident_layers': 'tests/godot/test_resident_layers.gd',
    'texture_upload': 'tests/godot/test_scene_texture_upload.gd',
    'alpha_reference': 'tests/godot/test_alpha_reference.gd',
    'emissive': 'tests/godot/test_emissive.gd',
    'decal_raster': 'tests/godot/test_decal_raster.gd',
    'room_reflections': 'tests/godot/test_room_reflections.gd',
    'worker_source': 'godot/scene_worker.gd',
}
DEFAULT_SUITES = ('legacy', 'admission', 'capture_config', 'filesystem')
# Runtime Shader.code reads and consumer pin loops are not preload calls.
# Their explicit edges are part of the source manifest, with the same byte pins
# as literal edges. Keep the legacy shader edge for the old finite consumer.
DECLARED_DEPENDENCIES = {
    'godot/scene_import.gd': ('godot/bgs_preview.gdshader',),
    'godot/scene_runtime.gd': ('godot/bgs_preview.gdshader',),
    'tests/godot/test_admission.gd': ('tests/godot/package_fixture.gd',),
}
# Existing accepted test uses a sibling path based on its own Script location.
# Permit ONLY this exact token expression for this source; do not allow an
# arbitrary computed resource merely because it names a declared module.
DECLARED_DYNAMIC_LOADS = {
    'tests/godot/test_admission.gd': {
        'get_script().resource_path.get_base_dir().path_join("package_fixture.gd")':
            'tests/godot/package_fixture.gd',
    },
}


def windows_host():
    return sources.windows_host()


def require(value, message):
    sources.require(value, message)


def source_tokens(data):
    return sources.source_tokens(data)


def resource_dependencies(data, source_name=None):
    """Compatibility wrapper over the shared scanner with test-owned declarations."""
    return sources.resource_dependencies(data, source_name, allowed=SOURCE_FILES,
                                         declared_dynamic_loads=DECLARED_DYNAMIC_LOADS)


def no_reparse(path):
    return sources.no_reparse(path)


def read_source(path):
    return sources.read_source(path)


def source_pin(data):
    return sources.source_pin(data)


def owned_path(path):
    return sources.owned_path(path)


def expected_pins(document):
    require(isinstance(document, dict) and isinstance(document.get('source_pins'), list),
            'test-plan source_pins required')
    return sources.pins_from_rows(document['source_pins'], allowed=SOURCE_FILES)


def source_closure(source, suites, expected_source_pins=None):
    """Compatibility shape ``(selected, blobs, dependencies)`` over the shared graph."""
    selected = DEFAULT_SUITES if suites is None else tuple(suites)
    require(selected and len(set(selected)) == len(selected)
            and all(key in SUITES for key in selected), 'explicit known unique suites required')
    closure = sources.source_closure(
        source, (sources.PROJECT_SOURCE, *(SUITES[key] for key in selected)),
        allowed=SOURCE_FILES, declared_dependencies=DECLARED_DEPENDENCIES,
        declared_dynamic_loads=DECLARED_DYNAMIC_LOADS,
        expected_source_pins=expected_source_pins, scanner=resource_dependencies)
    return selected, closure['blobs'], closure['dependencies']


def session_admission_fixture(case):
    """Synthetic startup IO only, no scene validation, renderer or device query.

    Matches C's observed public load_startup(argv)/claim(protected_paths) seam.
    All case files are exclusive children of this newly claimed staging case.
    """
    root = case / 'session-fixture'; inputs = root / 'inputs'; work = root / 'work'
    inputs.mkdir(parents=True); work.mkdir()
    def write(path, raw):
        with path.open('xb') as stream: stream.write(raw)
        require(path.read_bytes() == raw, 'startup fixture readback')
        return {'path': str(path), **source_pin(raw)}
    def encoded(value): return (json.dumps(value, separators=(',', ':')) + '\n').encode('utf-8')
    scene = write(inputs / 'scene.json', b'{}\n')
    config = write(inputs / 'capture.json', encoded({'schema': 'bgs-scene-capture-settings/v1'}))
    existing = work / 'existing'; existing.mkdir()
    witness = write(existing / 'witness.bin', b'existing-session-must-not-change\n')
    base = {'schema': 'bgs-scene-godot-session/v1', 'session_id': 'synthetic-startup',
            'scene': scene, 'capture_config': config, 'expected_device_name': 'synthetic-no-device-query',
            'work_root': str(work), 'output': str(work / 'fresh'), 'package_limits': {},
            'control_limits': {'max_request_bytes': 512, 'max_response_bytes': 4096}}
    cases = []
    def add(name, value=None, raw=None, valid=False, claim=None):
        pin = write(inputs / (name + '.json'), encoded(base if value is None else value) if raw is None else raw)
        args = ['--session', pin['path'], '--session-bytes', str(pin['bytes']), '--session-sha256', pin['sha256']]
        cases.append({'name': name, 'startup_pin': pin, 'argv': args, 'load_ok': valid, 'claim_ok': claim})
        return cases[-1]
    add('valid', valid=True, claim=True)
    add('bad-utf8', raw=b'\xff')
    add('duplicate-key', raw=b'{"schema":1,"schema":2}')
    value = copy.deepcopy(base); value['unexpected'] = True; add('unknown-root-key', value)
    value = copy.deepcopy(base); value['control_limits']['unknown'] = 1; add('unknown-control-limit', value)
    value = copy.deepcopy(base); value['package_limits']['unknown'] = 1; add('unknown-package-limit', value)
    value = copy.deepcopy(base); value['scene']['sha256'] = 'not-a-sha'; add('bad-scene-pin', value)
    value = copy.deepcopy(base); value['capture_config']['sha256'] = '0'*64; add('capture-pin-drift', value)
    value = copy.deepcopy(base); value['output'] = str(existing); add('existing-output', value, valid=True, claim=False)
    value = copy.deepcopy(base); value['output'] = str(inputs / 'forbidden'); add('protected-output', value, valid=True, claim=False)
    case_row = add('startup-length'); case_row['argv'][3] = str(case_row['startup_pin']['bytes'] + 1)
    case_row = add('startup-hash'); case_row['argv'][5] = '0'*64
    case_row = add('unknown-flag'); case_row['argv'][0] = '--unknown'
    case_row = add('repeated-flag'); case_row['argv'][2] = '--session'
    case_row = add('invalid-count'); case_row['argv'][3] = 'true'
    # Separate declared startup; never mutate an admitted IO object's limits.
    large = copy.deepcopy(base)
    large['output'] = str(work / 'fresh-bounded-rejection')
    large['control_limits'] = {'max_request_bytes': 65536, 'max_response_bytes': 49152}
    add('bounded-rejection', large, valid=True, claim=True)
    value = {'schema': 'bgs-scene-session-admission-fixture/v1', 'inputs': str(inputs), 'work_root': str(work),
              'cases': cases, 'witness': witness,
              'scope': 'synthetic startup and owned-file IO/control integration; scene content is not a BGS package'}
    value['bounded_rejection'] = {
        'startup_case': 'bounded-rejection', 'ready_reference_bytes': 33522,
        'reference_authority': 'MAIN actual06 Mixed ready byte-count metadata only; not a synthetic ready publication',
        'requests': [
            {'kind': 'ascii', 'codepoint': 120, 'repeat': 50000},
            {'kind': 'escaped_unicode', 'escape_codepoint': 92, 'unicode_codepoint': 233, 'repeat': 15000},
        ],
    }
    fixture_pin = write(root / 'fixture.json', encoded(value))
    return fixture_pin


def stage_tests(source, owner, case_name, filesystem_fixtures=False, reparse_directory=None,
                suites=None, expected_source_pins=None):
    source = Path(source); owner = Path(owner)
    require(source.name == 'bgs-scene' and (source / 'godot' / 'project.godot').is_file(), 'wrong product source root')
    require(source.is_absolute() and '..' not in source.parts, 'absolute nontraversing source root required')
    no_reparse(source)
    require(owner.is_absolute() and owner.is_dir() and owner != Path(owner.anchor), 'existing non-drive-root owner directory required')
    require('..' not in owner.parts, 'owner traversal refused')
    no_reparse(owner)
    owned_path(owner)
    owner = owner.resolve()
    require(not owner.is_relative_to(source) and not source.is_relative_to(owner), 'owned test root must not overlap product source')
    for name in ['TEMP', 'TMP']:
        value = os.environ.get(name)
        if value:
            temp = Path(value).resolve()
            require(not owner.is_relative_to(temp), 'system/shared temporary root is not a test work root')
    require(1 <= len(case_name) <= 80 and all(c in 'abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-' for c in case_name), 'safe new case name required')
    case = owner / case_name
    require(case.parent == owner and not os.path.lexists(case), 'case must be new, directly under owned root')
    require(filesystem_fixtures or reparse_directory is None, '--reparse-directory requires --filesystem-fixtures')
    if filesystem_fixtures:
        require(windows_host(), 'filesystem fixture profile is Windows ordinary DOS only')
        require(len(owner.drive) == 2 and owner.drive[1] == ':', 'filesystem fixture owner must be ordinary DOS, not UNC/device namespace')
    existing_reparse = None
    if reparse_directory is not None:
        candidate = Path(reparse_directory)
        require(candidate.is_absolute() and '..' not in candidate.parts and candidate != owner, 'absolute existing owned reparse leaf required')
        no_reparse(candidate.parent)
        require(candidate.parent.resolve().is_relative_to(owner), 'reparse fixture parent outside declared owned-root')
        info = candidate.lstat()  # Never resolve/follow the negative fixture itself.
        require(getattr(info, 'st_file_attributes', 0) & 0x400 and getattr(info, 'st_file_attributes', 0) & 0x10,
                'provided fixture must be an existing reparse directory, not a missing ordinary path')
        require(getattr(info, 'st_reparse_tag', 0) > 0, 'parent cannot report an unknown reparse tag as qualified coverage')
        existing_reparse = candidate
    selected, blobs, dependencies = source_closure(source, suites, expected_source_pins)
    require(not filesystem_fixtures or 'filesystem' in selected, 'filesystem fixtures require selected filesystem suite')
    case.mkdir()  # Parent exists/identity checked before the first side effect.
    pins = sources.publish_blobs(
        case, blobs, lambda name: 'godot/' + name if name.startswith('tests/') else name)
    env = {}
    for key, leaf in [('APPDATA', 'appdata'), ('LOCALAPPDATA', 'localappdata'), ('TEMP', 'tmp'), ('TMP', 'tmp')]:
        target = case / 'child' / leaf
        target.mkdir(parents=True, exist_ok=True)
        env[key] = str(target)
    def argv(name):
        entry = SUITES[name]
        resource = entry[6:] if entry.startswith('godot/') else entry
        return ['--headless', '--path', str(case / 'godot'), '--script', 'res://' + resource]
    test_keys = [key for key in selected if key not in ('legacy', 'worker_source', 'filesystem')]
    primary = 'admission' if 'admission' in test_keys else (test_keys[0] if test_keys else None)
    result = {'schema': 'bgs-scene-godot-memory-test-plan/v1', 'source_pins': pins,
              'argv_after_selected_executable': argv(primary) if primary else None,
              'child_environment_overrides': env, 'launch_performed': False,
              'scope': 'synthetic memory/strict JSON only; not rendering or native-export acceptance'}
    by_name = {row['source']: row for row in pins}
    def reachable(entry):
        seen = set()
        def walk(name):
            if name in seen: return
            seen.add(name)
            for edge in dependencies[name]: walk(edge)
        walk('godot/project.godot'); walk(entry)
        return [dict(by_name[name]) for name in blobs if name in seen]
    result.update(case=str(case), source_root=str(source), selected_suites=list(selected),
                  source_roster={'product': [name for name in blobs if name in PRODUCT_FILES],
                                 'gdscript_tests': [name for name in blobs if name in GDSCRIPT_TEST_FILES]},
                  source_dependencies={name: [dict(by_name[dependency]) for dependency in rows] for name, rows in dependencies.items()},
                  declared_dependencies={name: list(DECLARED_DEPENDENCIES.get(name, ())) for name in blobs},
                  declared_dynamic_loads={name: dict(DECLARED_DYNAMIC_LOADS.get(name, {})) for name in blobs},
                  consumer_source_pins={key: reachable(SUITES[key]) for key in selected},
                  dependency_scope='selected suite closure; lexical res:// literals plus explicit runtime shader edges; not general GDScript semantics',
                  headless_suites={key: argv(key) for key in test_keys})
    require(all(read_source(source / name) == data for name, data in blobs.items()), 'source changed during staging')
    if filesystem_fixtures:
        ordinary = case / 'filesystem' / 'ordinary'
        ordinary.mkdir(parents=True)
        data = b'bgs-scene-owned-path-fixture-v1\n'
        data_file = ordinary / 'payload.bin'
        with data_file.open('xb') as stream:
            stream.write(data)
        reparse = existing_reparse or (case / 'filesystem' / 'directory-reparse')
        if existing_reparse is None:
            # Built-in filesystem operation only; no DLL/PowerShell/process helper.
            # Permission failure is a setup failure, never a skipped negative PASS.
            os.symlink(ordinary, reparse, target_is_directory=True)
        info = reparse.lstat()
        require(getattr(info, 'st_file_attributes', 0) & 0x400 and getattr(info, 'st_reparse_tag', 0) > 0,
                'actual reparse fixture was not created/observed')
        fixture = {'schema': 'bgs-scene-godot-path-fixture/v1', 'owned_root': str(owner),
                   'ordinary_directory': str(ordinary),
                   'ordinary_pin': {'path': str(data_file), 'bytes': len(data), 'sha256': hashlib.sha256(data).hexdigest()},
                   'absent_file': str(ordinary / 'absent.bin'), 'reparse_directory': str(reparse),
                   'reparse_tag': int(info.st_reparse_tag)}
        encoded = (json.dumps(fixture, ensure_ascii=False, indent=2) + '\n').encode('utf-8')
        fixture_path = case / 'filesystem' / 'fixture.json'
        with fixture_path.open('xb') as stream:
            stream.write(encoded)
        fixture_pin = {'path': str(fixture_path), 'bytes': len(encoded), 'sha256': hashlib.sha256(encoded).hexdigest()}
        result['filesystem_test'] = {'fixture_pin': fixture_pin, 'parent_observed_reparse_tag': int(info.st_reparse_tag),
            'reparse_creation': 'existing caller-owned fixture' if existing_reparse is not None else 'Python os.symlink directory',
            'argv_after_selected_executable': ['--headless', '--path', str(case / 'godot'), '--script', 'res://tests/godot/test_filesystem.gd',
                '--', '--fixture', str(fixture_path), '--fixture-bytes', str(len(encoded)), '--fixture-sha256', fixture_pin['sha256']],
            'scope': 'finite owned filesystem helper tests; no renderer/exporter acceptance'}
        result['headless_suites']['filesystem'] = result['filesystem_test']['argv_after_selected_executable']
    if 'session_admission' in selected:
        fixture_pin = session_admission_fixture(case)
        result['session_admission_fixture'] = fixture_pin
        result['headless_suites']['session_admission'] += ['--', '--fixture', fixture_pin['path'],
            '--fixture-bytes', str(fixture_pin['bytes']), '--fixture-sha256', fixture_pin['sha256']]
        if primary == 'session_admission': result['argv_after_selected_executable'] = result['headless_suites']['session_admission']
    require(all(read_source(source / name) == data for name, data in blobs.items()), 'source changed before test-plan publication')
    with (case / 'test-plan.json').open('x', encoding='utf-8') as stream:
        json.dump(result, stream, ensure_ascii=False, indent=2)
    return result


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--owned-root', type=Path, required=True)
    ap.add_argument('--case-name', required=True)
    ap.add_argument('--filesystem-fixtures', action='store_true', help='Parent-only Windows fixture preparation; never runs tests')
    ap.add_argument('--reparse-directory', type=Path)
    ap.add_argument('--suite', action='append', choices=tuple(SUITES), help='Repeat to select explicit suite roots; defaults retain finite legacy test sources')
    ap.add_argument('--source-pins', type=Path, help='Prior test-plan.json pins; require exact selected closure and bytes before allocation')
    args = ap.parse_args()
    expected = None
    if args.source_pins:
        def unique_pairs(pairs):
            value = {}
            for key, item in pairs:
                require(key not in value, 'duplicate source manifest JSON key')
                value[key] = item
            return value
        document = json.loads(read_source(args.source_pins).decode('utf-8', 'strict'), object_pairs_hook=unique_pairs)
        expected = expected_pins(document)
    result = stage_tests(Path(__file__).resolve().parents[2], args.owned_root, args.case_name,
                          args.filesystem_fixtures, args.reparse_directory, args.suite, expected)
    print(json.dumps({'test_plan': str(Path(result['case']) / 'test-plan.json'), 'source_count': len(result['source_pins']), 'launch_performed': False}))


if __name__ == '__main__':
    main()
