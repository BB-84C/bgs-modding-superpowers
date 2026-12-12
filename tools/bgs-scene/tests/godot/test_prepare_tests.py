"""Pure staging tests; only explicitly owned synthetic scratch is writable."""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch
import unittest

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location('staging_under_test', HERE / 'prepare_tests.py')
stager = importlib.util.module_from_spec(spec)
spec.loader.exec_module(stager)
SCRATCH = None

# Deliberately independent of the production roster. These are synthetic bytes,
# not runnable Godot fixtures, and exercise the staging graph rather than Godot.
FIXTURE = {
    'godot/project.godot': b'config_version=5\n',
    'godot/scene_import.gd': b'const R = preload("res://scene_runtime.gd")\n',
    'godot/scene_runtime.gd': b'const V = preload("res://scene_package_validation.gd")\n',
    'godot/scene_package_validation.gd': b'const A = preload("res://scene_json_admission.gd")\n',
    'godot/scene_json_admission.gd': b'extends RefCounted\n',
    'godot/scene_capture_config.gd': b'extends RefCounted\n',
    'godot/bgs_preview.gdshader': b'shader_type spatial;\n',
    'tests/godot/package_fixture.gd': b'const V = preload("res://scene_package_validation.gd")\n',
    'tests/godot/test_admission.gd': b'const F = preload("res://tests/godot/package_fixture.gd")\n',
    'tests/godot/test_capture_config.gd': b'const C = preload("res://scene_capture_config.gd")\n',
    'tests/godot/test_filesystem.gd': b'const V = preload("res://scene_package_validation.gd")\n',
    'godot/scene_control.gd': b'const C = preload("res://scene_capture_config.gd")\n',
    'tests/godot/test_control.gd': b'const C = preload("res://scene_control.gd")\n',
    'godot/scene_session_io.gd': b'const A = preload("res://scene_json_admission.gd")\n',
    'godot/scene_worker.gd': b'const IO = preload("res://scene_session_io.gd")\nconst R = preload("res://scene_runtime.gd")\n',
    'tests/godot/test_session_admission.gd': b'const IO = preload("res://scene_session_io.gd")\n',
    'tests/godot/test_runtime_contract.gd': b'const R = preload("res://scene_runtime.gd")\n',
}


class Tests(unittest.TestCase):
    def setUp(self):
        if SCRATCH is None or not SCRATCH.is_absolute() or not SCRATCH.is_dir() or SCRATCH == Path(SCRATCH.anchor):
            raise RuntimeError('Use explicit --scratch-root; system tempfile destinations are forbidden')
        self.before = {p.name for p in Path(SCRATCH.anchor).iterdir()}

    def tearDown(self):
        self.assertEqual(self.before, {p.name for p in Path(SCRATCH.anchor).iterdir()})

    def product(self, root):
        source = root / 'bgs-scene'
        for name, data in FIXTURE.items():
            path = source / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        return source

    def assert_readback(self, source, case, result):
        by_name = {row['source']: row for row in result['source_pins']}
        for name, row in by_name.items():
            data = (source / name).read_bytes()
            self.assertEqual((case / row['path']).read_bytes(), data)
            self.assertEqual(row['bytes'], len(data))
            self.assertEqual(row['sha256'], hashlib.sha256(data).hexdigest())
            for dependency in result['source_dependencies'][name]:
                self.assertEqual(dependency, by_name[dependency['source']])
        self.assertEqual(json.loads((case / 'test-plan.json').read_text()), result)
        self.assertFalse(result['launch_performed'])
        return by_name

    def test_default_finite_compatibility_and_transitive_runtime_shader(self):
        with TemporaryDirectory(dir=SCRATCH, prefix='staging-') as temporary:
            root = Path(temporary); source = self.product(root); owner = root / 'owned'; owner.mkdir()
            result = stager.stage_tests(source, owner, 'legacy')
            pins = self.assert_readback(source, owner / 'legacy', result)
            expected = {'godot/' + name for name in ('project.godot', 'scene_import.gd', 'scene_runtime.gd',
                        'scene_package_validation.gd', 'scene_json_admission.gd', 'bgs_preview.gdshader', 'scene_capture_config.gd')}
            expected |= {'tests/godot/' + name for name in ('package_fixture.gd', 'test_admission.gd', 'test_filesystem.gd', 'test_capture_config.gd')}
            self.assertEqual(set(pins), expected)
            self.assertEqual(result['argv_after_selected_executable'][-1], 'res://tests/godot/test_admission.gd')
            self.assertEqual(set(result['headless_suites']), {'admission', 'capture_config'})
            self.assertEqual(result['source_dependencies']['godot/scene_runtime.gd'],
                             [pins['godot/scene_package_validation.gd'], pins['godot/bgs_preview.gdshader']])
            self.assertIn(pins['godot/bgs_preview.gdshader'], result['consumer_source_pins']['legacy'])
            old = {row['path']: (owner / 'legacy' / row['path']).read_bytes() for row in pins.values()}
            with self.assertRaises(ValueError):
                stager.stage_tests(source, owner, 'legacy')
            self.assertEqual(old, {name: (owner / 'legacy' / name).read_bytes() for name in old})

    def test_explicit_control_session_suites_do_not_copy_unrelated_product(self):
        with TemporaryDirectory(dir=SCRATCH, prefix='staging-') as temporary:
            root = Path(temporary); source = self.product(root); owner = root / 'owned'; owner.mkdir()
            result = stager.stage_tests(source, owner, 'pure', suites=('control', 'session_admission'))
            pins = self.assert_readback(source, owner / 'pure', result)
            self.assertEqual(set(pins), {'godot/project.godot', 'godot/scene_control.gd',
                'godot/scene_capture_config.gd', 'godot/scene_session_io.gd', 'godot/scene_json_admission.gd',
                'tests/godot/test_control.gd', 'tests/godot/test_session_admission.gd'})
            self.assertEqual(set(result['headless_suites']), {'control', 'session_admission'})
            self.assertNotIn('godot/scene_worker.gd', pins)
            self.assertNotIn('godot/bgs_preview.gdshader', pins)
            fixture_pin = result['session_admission_fixture']
            raw = Path(fixture_pin['path']).read_bytes()
            self.assertEqual(hashlib.sha256(raw).hexdigest(), fixture_pin['sha256'])
            self.assertEqual(len(raw), fixture_pin['bytes'])
            fixture = json.loads(raw)
            self.assertFalse((Path(fixture['work_root']) / 'fresh').exists())
            self.assertEqual(Path(fixture['witness']['path']).read_bytes(), b'existing-session-must-not-change\n')
            for row in fixture['cases']:
                content = Path(row['startup_pin']['path']).read_bytes()
                self.assertEqual(len(content), row['startup_pin']['bytes'])
                self.assertEqual(hashlib.sha256(content).hexdigest(), row['startup_pin']['sha256'])
            valid = next(row for row in fixture['cases'] if row['name'] == 'valid')
            startup = json.loads(Path(valid['startup_pin']['path']).read_bytes())
            self.assertEqual(Path(startup['output']).parent, Path(startup['work_root']))
            self.assertEqual(startup['control_limits'], {'max_request_bytes': 512, 'max_response_bytes': 4096})
            self.assertEqual(json.loads(Path(startup['capture_config']['path']).read_bytes()), {'schema': 'bgs-scene-capture-settings/v1'})
            self.assertEqual(result['headless_suites']['session_admission'][-6:],
                             ['--fixture', fixture_pin['path'], '--fixture-bytes', str(fixture_pin['bytes']), '--fixture-sha256', fixture_pin['sha256']])

    def test_actual_io_integration_test_source_has_complete_staged_closure(self):
        # Use the D-owned real GDScript bytes, not a fake array-only substitute.
        # Other modules stay synthetic: this test proves staging, NOT GDScript execution.
        actual = (HERE / 'test_session_admission.gd').read_bytes()
        with TemporaryDirectory(dir=SCRATCH, prefix='staging-') as temporary:
            root = Path(temporary); source = self.product(root); owner = root / 'owned'; owner.mkdir()
            (source / 'tests/godot/test_session_admission.gd').write_bytes(actual)
            control = source / 'godot/scene_control.gd'
            original = control.read_bytes(); control.unlink()
            with self.assertRaises((ValueError, FileNotFoundError)):
                stager.stage_tests(source, owner, 'missing', suites=('session_admission',))
            self.assertEqual(list(owner.iterdir()), [])
            control.write_bytes(original)
            result = stager.stage_tests(source, owner, 'complete', suites=('session_admission',))
            pins = self.assert_readback(source, owner / 'complete', result)
            self.assertEqual((owner / 'complete' / pins['tests/godot/test_session_admission.gd']['path']).read_bytes(), actual)
            edges = result['source_dependencies']['tests/godot/test_session_admission.gd']
            self.assertEqual({row['source'] for row in edges}, {'godot/scene_session_io.gd',
                             'godot/scene_json_admission.gd', 'godot/scene_package_validation.gd', 'godot/scene_control.gd'})
            self.assertIn(pins['godot/scene_control.gd'], edges)
            self.assertNotIn('godot/scene_runtime.gd', pins)
            self.assertNotIn('godot/scene_worker.gd', pins)

    def test_large_rejection_uses_separate_legal_startup_and_encoded_byte_bounds(self):
        with TemporaryDirectory(dir=SCRATCH, prefix='staging-') as temporary:
            root = Path(temporary); source = self.product(root); owner = root / 'owned'; owner.mkdir()
            result = stager.stage_tests(source, owner, 'bounds', suites=('session_admission',))
            fixture = json.loads(Path(result['session_admission_fixture']['path']).read_bytes())
            original = next(row for row in fixture['cases'] if row['name'] == 'valid')
            large = next(row for row in fixture['cases'] if row['name'] == 'bounded-rejection')
            small_startup = json.loads(Path(original['startup_pin']['path']).read_bytes())
            large_raw = Path(large['startup_pin']['path']).read_bytes()
            large_startup = json.loads(large_raw)
            self.assertEqual(small_startup['control_limits'], {'max_request_bytes': 512, 'max_response_bytes': 4096})
            self.assertEqual(large_startup['control_limits'], {'max_request_bytes': 65536, 'max_response_bytes': 49152})
            self.assertNotEqual(large_startup['output'], small_startup['output'])
            self.assertEqual(Path(large_startup['output']).parent, Path(fixture['work_root']))
            self.assertFalse(Path(large_startup['output']).exists())
            self.assertEqual(len(large_raw), large['startup_pin']['bytes'])
            self.assertEqual(hashlib.sha256(large_raw).hexdigest(), large['startup_pin']['sha256'])
            recipe = fixture['bounded_rejection']
            self.assertEqual(recipe['ready_reference_bytes'], 33522)
            self.assertLess(recipe['ready_reference_bytes'], large_startup['control_limits']['max_response_bytes'])
            self.assertEqual(recipe['reference_authority'], 'MAIN actual06 Mixed ready byte-count metadata only; not a synthetic ready publication')
            for item in recipe['requests']:
                key = (chr(item['codepoint']) if item['kind'] == 'ascii' else chr(item['escape_codepoint']) + chr(item['unicode_codepoint'])) * item['repeat']
                request = {'schema': 'bgs-scene-godot-control/v1', 'session_id': large_startup['session_id'],
                           'sequence': 1, 'request_id': 'large-rejection-1',
                           'scene': {'dataset_id': 'synthetic-io', 'revision': 1, 'entry_sha256': 'a'*64},
                           'op': 'state.apply', 'payload': {'expected_state_revision': 0, 'placements': {key: [1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1]}}}
                raw = json.dumps(request, ensure_ascii=False, sort_keys=True, separators=(',', ':')).encode('utf-8')
                self.assertLessEqual(len(raw), 65536)
                self.assertGreater(len(json.dumps(key, ensure_ascii=False).encode('utf-8')), 49152)
                if item['kind'] == 'ascii': self.assertEqual(len(key.encode('utf-8')), 50000)
                else: self.assertLess(len(key.encode('utf-8')), 49152) # encoding, not raw Unicode length, crosses the cap

    def test_missing_unknown_dependency_and_pin_drift_fail_before_allocation(self):
        for mutation in ('missing', 'unknown', 'escape', 'pin_drift', 'pin_missing', 'pin_dangling', 'unknown_suite'):
            with self.subTest(mutation=mutation), TemporaryDirectory(dir=SCRATCH, prefix='staging-') as temporary:
                root = Path(temporary); source = self.product(root); owner = root / 'owned'; owner.mkdir()
                kwargs = {'suites': ('control',)}
                expected = {name: {'bytes': len(FIXTURE[name]), 'sha256': hashlib.sha256(FIXTURE[name]).hexdigest()}
                            for name in ('godot/project.godot', 'godot/scene_control.gd', 'godot/scene_capture_config.gd', 'tests/godot/test_control.gd')}
                if mutation == 'missing': (source / 'godot/scene_capture_config.gd').unlink()
                elif mutation in ('unknown', 'escape'):
                    resource = 'res://undeclared.gd' if mutation == 'unknown' else 'res://../outside.gd'
                    (source / 'godot/scene_control.gd').write_text('const Bad = preload("' + resource + '")\n')
                elif mutation.startswith('pin_'):
                    if mutation == 'pin_drift': expected['godot/scene_control.gd']['sha256'] = '0' * 64
                    elif mutation == 'pin_missing': del expected['godot/scene_capture_config.gd']
                    else: expected['godot/scene_worker.gd'] = expected['godot/scene_control.gd']
                    kwargs['expected_source_pins'] = expected
                else: kwargs['suites'] = ('not-a-suite',)
                with self.assertRaises((ValueError, FileNotFoundError)):
                    stager.stage_tests(source, owner, 'case', **kwargs)
                self.assertEqual(list(owner.iterdir()), [])

    def test_source_changes_between_graph_and_allocation_are_refused(self):
        with TemporaryDirectory(dir=SCRATCH, prefix='staging-') as temporary:
            root = Path(temporary); source = self.product(root); owner = root / 'owned'; owner.mkdir()
            original = stager.resource_dependencies
            def mutate(data, source_name=None):
                result = original(data, source_name)
                (source / 'godot/project.godot').write_bytes(b'changed after read\n')
                return result
            with patch.object(stager, 'resource_dependencies', side_effect=mutate):
                with self.assertRaises(ValueError):
                    stager.stage_tests(source, owner, 'case', suites=('control',))
            self.assertEqual(list(owner.iterdir()), [])

    def test_resource_scanner_handles_literals_comments_multiline_and_rejects_computed_loads(self):
        data = b'''# preload("res://ignored.gd")
const text = "load('res://ignored2.gd')"
const doc = """preload("res://ignored3.gd")"""
const A = preload(
    "res://scene_control.gd")
var b = FileAccess.get_file_as_string(ProjectSettings.globalize_path("res://bgs_preview.gdshader"))
'''
        self.assertEqual(stager.resource_dependencies(data), ['godot/scene_control.gd', 'godot/bgs_preview.gdshader'])
        sibling = b'var fixture = load(get_script().resource_path.get_base_dir().path_join("package_fixture.gd"))'
        self.assertEqual(stager.resource_dependencies(sibling, 'tests/godot/test_admission.gd'), ['tests/godot/package_fixture.gd'])
        for body, name in ((sibling, 'godot/scene_control.gd'),
                           (sibling.replace(b'package_fixture.gd', b'other.gd'), 'tests/godot/test_admission.gd')):
            with self.assertRaises(ValueError): stager.resource_dependencies(body, name)
        for expression in ('load("res://" + name)', 'preload(variable)', 'load("res://missing.txt")', 'load("res://godot/scene_control.gd")'):
            with self.subTest(expression=expression), self.assertRaises(ValueError):
                stager.resource_dependencies(expression.encode())

    def test_shader_include_is_a_pinned_dependency_not_a_gdscript_comment(self):
        data = b'#include "res://position_contrast.gdshaderinc"\n'
        self.assertEqual(stager.resource_dependencies(data, 'godot/bgs_preview.gdshader'),
                         ['godot/position_contrast.gdshaderinc'])
        self.assertEqual(stager.resource_dependencies(data, 'godot/scene_runtime.gd'), [])

    def test_cycles_are_bounded_and_duplicate_edges_collapse(self):
        with TemporaryDirectory(dir=SCRATCH, prefix='staging-') as temporary:
            root = Path(temporary); source = self.product(root); owner = root / 'owned'; owner.mkdir()
            (source / 'godot/scene_capture_config.gd').write_bytes(b'const C = preload("res://scene_control.gd")\nconst D = preload("res://scene_control.gd")\n')
            result = stager.stage_tests(source, owner, 'case', suites=('control',))
            pins = self.assert_readback(source, owner / 'case', result)
            self.assertEqual(result['source_dependencies']['godot/scene_capture_config.gd'], [pins['godot/scene_control.gd']])

    def test_pinned_restage_and_manifest_validation(self):
        with TemporaryDirectory(dir=SCRATCH, prefix='staging-') as temporary:
            root = Path(temporary); source = self.product(root); owner = root / 'owned'; owner.mkdir()
            first = stager.stage_tests(source, owner, 'first', suites=('control',))
            expected = stager.expected_pins(first)
            second = stager.stage_tests(source, owner, 'second', suites=('control',), expected_source_pins=expected)
            self.assertEqual(first['source_pins'], second['source_pins'])
            self.assert_readback(source, owner / 'second', second)
            for rows in (first['source_pins'] * 2, [{'source': 'bad'}],
                         [dict(first['source_pins'][0], bytes=True)]):
                with self.assertRaises(ValueError): stager.expected_pins({'source_pins': rows})

    def test_paths_platform_and_reparse_fail_before_allocation(self):
        with TemporaryDirectory(dir=SCRATCH, prefix='staging-') as temporary:
            root = Path(temporary); source = self.product(root); owner = root / 'owned'; owner.mkdir()
            for candidate in (source, Path(source.anchor)):
                with self.assertRaises(ValueError): stager.stage_tests(source, candidate, 'case')
            with patch.dict(os.environ, TEMP=str(owner), TMP=str(owner)):
                with self.assertRaises(ValueError): stager.stage_tests(source, owner, 'case')
            with self.assertRaises(ValueError): stager.stage_tests(source, owner, '../case')
            for part in ('Stock Game', 'steamapps', 'My Drive', 'Dropbox', 'OneDrive'):
                protected = root / part / 'owned'
                protected.mkdir(parents=True)
                with self.assertRaises(ValueError): stager.stage_tests(source, protected, 'case')
                self.assertEqual(list(protected.iterdir()), [])
            with patch.object(stager, 'windows_host', return_value=False):
                with self.assertRaises(ValueError): stager.stage_tests(source, owner, 'case', filesystem_fixtures=True)
            # Metadata injection tests the real no_reparse guard, no symlink privilege needed.
            info = (source / 'godot/scene_capture_config.gd').lstat()
            class Reparse:
                st_mode = info.st_mode
                st_file_attributes = 0x400
            original = Path.lstat
            def metadata(path, *args, **kwargs):
                return Reparse() if path == source / 'godot/scene_capture_config.gd' else original(path, *args, **kwargs)
            with patch.object(Path, 'lstat', metadata):
                with self.assertRaises(ValueError): stager.stage_tests(source, owner, 'case', suites=('control',))
            self.assertEqual(list(owner.iterdir()), [])


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--scratch-root', type=Path, required=True)
    SCRATCH = parser.parse_args().scratch_root
    if not SCRATCH.is_absolute() or not SCRATCH.is_dir() or SCRATCH == Path(SCRATCH.anchor):
        raise SystemExit('explicit existing owned scratch directory required')
    stager.no_reparse(SCRATCH)
    for name in ('TEMP', 'TMP'):
        value = os.environ.get(name)
        if value and SCRATCH.resolve().is_relative_to(Path(value).resolve()):
            raise SystemExit('shared/system temp scratch refused')
    before = {p.name for p in Path(SCRATCH.anchor).iterdir()}
    result = unittest.TextTestRunner(verbosity=2).run(unittest.defaultTestLoader.loadTestsFromTestCase(Tests))
    assert before == {p.name for p in Path(SCRATCH.anchor).iterdir()}
    if not result.wasSuccessful(): raise SystemExit(1)
