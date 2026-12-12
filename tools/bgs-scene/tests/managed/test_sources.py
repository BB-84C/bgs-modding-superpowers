"""Pure SOURCE-stage tests for the shared Godot closure module (lane D).

No Godot, native target, MCP, build, Git or supervised OS process is started.
Synthetic products match the producer shape (literal ``const DEPENDENCIES`` +
``res://`` preloads) and live only under the caller-owned BGS_SCENE_OWNED_SCRATCH root.
The real product is also staged to check its actual transitive SOURCE pins.
"""
import importlib.util
import json
import os
from pathlib import Path
import shutil
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
PRODUCT = HERE.parents[1]
SHARED_PATH = PRODUCT / 'scripts' / 'godot_sources.py'
PREPARE_PATH = PRODUCT / 'tests' / 'godot' / 'prepare_tests.py'


def _load(name, path):
    if not path.is_file():
        raise ImportError('missing module under test: ' + str(path))
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise ImportError('cannot load module under test: ' + str(path))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


sources = _load('bgs_scene_godot_sources', SHARED_PATH)
prepare = _load('bgs_scene_prepare_tests', PREPARE_PATH)


def scratch_base():
    """Owned lane scratch only; no system temp, drive root or cloud root."""
    value = os.environ.get('BGS_SCENE_OWNED_SCRATCH')
    if not value:
        raise unittest.SkipTest('set BGS_SCENE_OWNED_SCRATCH to a private directory')
    base = Path(value)
    if not base.is_absolute() or base == Path(base.anchor):
        raise SystemExit('absolute non-drive-root scratch required')
    resolved = base.resolve()
    for key in ('TEMP', 'TMP'):
        configured = os.environ.get(key)
        if configured and resolved.is_relative_to(Path(configured).resolve()):
            raise SystemExit('shared/system temp scratch refused')
    sources.no_reparse(resolved)
    resolved.mkdir(parents=True, exist_ok=True)
    return resolved


def independent_const_names(data):
    """Independent narrow reader of the literal ``const DEPENDENCIES`` array.

    Deliberately does not call the product parser: the coverage test must derive
    required reads from the artifact itself, not from a roster written here.
    """
    text = data.decode('utf-8')
    start = text.find('const DEPENDENCIES')
    if start < 0:
        raise AssertionError('literal const DEPENDENCIES missing')
    begin = text.find('[', start)
    if begin < 0:
        raise AssertionError('DEPENDENCIES is not a literal array')
    names = []; value = None; index = begin + 1
    while index < len(text):
        char = text[index]
        if value is not None:
            if char == '\\':
                raise AssertionError('escaped DEPENDENCIES name is unsupported')
            if char == '"':
                names.append(value); value = None
            else:
                value += char
        elif char == '"':
            value = ''
        elif char == ']':
            break
        elif char in ',' or char.isspace():
            pass
        else:
            raise AssertionError('non-literal DEPENDENCIES entry')
        index += 1
    if value is not None:
        raise AssertionError('unterminated DEPENDENCIES string')
    return names


WORKER_CONST = (b'const Validation = preload("res://scene_package_validation.gd")\n'
                b'const Runtime = preload("res://scene_runtime.gd")\n'
                b'const SceneControl = preload("res://scene_control.gd")\n'
                b'const SessionIO = preload("res://scene_session_io.gd")\n'
                b'const Residency = preload("res://scene_residency_capture.gd")\n'
                b'const DEPENDENCIES = ["scene_worker.gd","scene_session_io.gd","scene_control.gd",\n'
                b'\t"scene_runtime.gd","scene_capture_config.gd","scene_package_validation.gd",\n'
                b'\t"scene_json_admission.gd","bgs_preview.gdshader","position_contrast.gdshaderinc","project.godot"]\n')

GODOT = {
    'godot/project.godot': b'config_version=5\n',
    'godot/scene_package_validation.gd': b'extends RefCounted\n',
    'godot/scene_json_admission.gd': b'extends RefCounted\n',
    'godot/scene_capture_config.gd': b'extends RefCounted\n',
    'godot/scene_runtime.gd': b'const V = preload("res://scene_package_validation.gd")\n',
    'godot/scene_control.gd': b'const A = preload("res://scene_json_admission.gd")\n',
    'godot/scene_session_io.gd': b'const V = preload("res://scene_package_validation.gd")\n',
    'godot/scene_residency_capture.gd': b'const P = preload("res://scene_residency_package.gd")\n',
    'godot/scene_residency_package.gd': b'const C = preload("res://scene_cell_residency.gd")\n',
    'godot/scene_cell_residency.gd': b'extends RefCounted\n',
    'godot/bgs_preview.gdshader': b'shader_type spatial;\n#include "res://position_contrast.gdshaderinc"\n',
    'godot/position_contrast.gdshaderinc': b'// synthetic included shader\n',
}
SCRIPTS = {
    'scripts/godot_sources.py': b'# synthetic product module\n',
    'scripts/godot_win32.py': b'# synthetic product module\n',
    'scripts/godot_witness.py': b'# synthetic product module\n',
    'scripts/godot_managed.py': b'# synthetic product module\n',
    'scripts/godot_host.py': b'# synthetic product module\n',
    'scripts/godot_session.py': b'# synthetic product module\n',
}
REGISTRY = {'scripts/godot_runtime_profiles.json':
            b'{"schema":"bgs-scene-godot-runtime-profiles/v1","profiles":[]}\n'}


class SourceStageTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.scratch = scratch_base()
        cls.drive_before = {entry.name for entry in Path(cls.scratch.anchor).iterdir()}

    @classmethod
    def tearDownClass(cls):
        current = {entry.name for entry in Path(cls.scratch.anchor).iterdir()}
        if current != cls.drive_before:
            raise AssertionError('drive root gained entries during SOURCE tests')

    def setUp(self):
        self.owner = Path(tempfile.mkdtemp(dir=self.scratch, prefix='case-'))

    def tearDown(self):
        shutil.rmtree(self.owner, ignore_errors=True)

    def product(self, name='bgs-scene', worker=WORKER_CONST, godot=None, scripts=None,
                registry=None, parent=None):
        root = (parent or self.owner) / name
        files = dict(GODOT if godot is None else godot)
        files['godot/scene_worker.gd'] = worker
        files.update(SCRIPTS if scripts is None else scripts)
        files.update(REGISTRY if registry is None else registry)
        for relative, data in files.items():
            path = root / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        return root

    def instance(self, leaf='instance'):
        work = self.owner / 'work'
        work.mkdir(exist_ok=True)
        return work / leaf

    def closure(self, root):
        return sources.source_closure(
            root, sources.WORKER_ROOTS, allowed=sources.PRODUCT_ALLOWED,
            declared_dependencies=sources.PRODUCT_DECLARED_DEPENDENCIES,
            declared_dynamic_loads={})

    def test_shared_module_imports_only_standard_library(self):
        allowed = {'hashlib', 'json', 'os', 'pathlib', 'stat'}
        for line in SHARED_PATH.read_text(encoding='utf-8').splitlines():
            stripped = line.strip()
            if stripped.startswith('import '):
                self.assertIn(stripped.split()[1], allowed)
            elif stripped.startswith('from '):
                self.assertIn(stripped.split()[1], allowed)

    def test_prepare_tests_delegates_to_the_shared_module(self):
        self.assertEqual(Path(prepare.sources.__file__).resolve(), SHARED_PATH.resolve())
        self.assertEqual(prepare.SOURCE_FILES, sources.GODOT_FILES + prepare.GDSCRIPT_TEST_FILES)
        self.assertEqual(prepare.PRODUCT_FILES, sources.GODOT_FILES)

    def test_worker_const_covers_every_actual_declared_read(self):
        actual = (PRODUCT / sources.WORKER_SOURCE).read_bytes()
        names = independent_const_names(actual)
        # The shader include is both a transitive staged input and a direct worker pin.
        self.assertIn('position_contrast.gdshaderinc', names)
        self.assertEqual(len(names), len(set(names)))
        closure = self.closure(PRODUCT)
        required = {'godot/' + name for name in names}
        self.assertIn(sources.WORKER_SOURCE, required)
        for name in sorted(required):
            self.assertIn(name, closure['blobs'], 'actual declared read not staged: ' + name)
            self.assertEqual(closure['pins'][name], sources.source_pin((PRODUCT / name).read_bytes()))
        residency = 'godot/scene_residency_capture.gd'
        self.assertEqual(set(closure['dependencies'][sources.WORKER_SOURCE]),
                         (required - {sources.WORKER_SOURCE}) | {residency})
        for name in (residency, 'godot/scene_residency_package.gd', 'godot/scene_cell_residency.gd'):
            self.assertEqual(closure['pins'][name], sources.source_pin((PRODUCT / name).read_bytes()))
        self.assertNotIn('godot/preview.json', closure['blobs'])
        self.assertEqual(independent_const_names(WORKER_CONST), names)

    def test_removing_each_actual_declared_dependency_fails_before_allocation(self):
        names = independent_const_names(WORKER_CONST)
        self.assertTrue(names)
        for name in names:
            with self.subTest(dependency=name):
                root = self.product()
                (root / 'godot' / name).unlink()
                target = self.instance('failed-' + name.replace('.', '-'))
                with self.assertRaises((ValueError, FileNotFoundError)):
                    sources.stage_product(root, target)
                self.assertFalse(os.path.lexists(target))

    def test_computed_or_dynamic_dependencies_constant_is_refused(self):
        for worker in (b'const DEPENDENCIES = names\n',
                       b'const DEPENDENCIES = ["project.godot"] + extra\n',
                       b'const DEPENDENCIES = get_dependencies()\n',
                       b'const DEPENDENCIES: Array = ["project.godot"]\n'):
            with self.subTest(worker=worker):
                root = self.product()
                (root / 'godot/scene_worker.gd').write_bytes(worker)
                with self.assertRaises(ValueError):
                    self.closure(root)

    def test_unsafe_or_unrostered_declared_dependency_is_refused(self):
        for value in ('"../escape.gd"', '"sub/dir.gd"', '"unrostered.gd"', '"..\\\\x.gd"'):
            with self.subTest(dependency=value):
                worker = ('const DEPENDENCIES = ["project.godot",' + value + ']\n').encode()
                root = self.product()
                (root / 'godot/scene_worker.gd').write_bytes(worker)
                with self.assertRaises(ValueError):
                    self.closure(root)

    def test_shader_explicit_edge_is_retained_without_a_literal_read(self):
        closure = sources.source_closure(
            PRODUCT, ('godot/scene_runtime.gd',), allowed=sources.PRODUCT_ALLOWED,
            declared_dependencies=sources.PRODUCT_DECLARED_DEPENDENCIES,
            declared_dynamic_loads={})
        self.assertIn('godot/bgs_preview.gdshader', closure['blobs'])
        self.assertIn('godot/bgs_preview.gdshader',
                      closure['dependencies']['godot/scene_runtime.gd'])

    def test_runtime_preview_path_is_not_a_source_read_or_a_general_exemption(self):
        path_lookup = b'var path = ProjectSettings.globalize_path("res://preview.json")'
        self.assertEqual(sources.resource_dependencies(
            path_lookup, 'godot/scene_runtime.gd', allowed=sources.PRODUCT_ALLOWED), [])
        for data, source_name in (
            (path_lookup, 'godot/scene_worker.gd'),
            (b'var asset = preload("res://preview.json")', 'godot/scene_runtime.gd'),
        ):
            with self.assertRaisesRegex(ValueError, 'unrostered literal resource'):
                sources.resource_dependencies(data, source_name, allowed=sources.PRODUCT_ALLOWED)

    def test_accepted_exact_dynamic_load_rule_is_retained(self):
        expression = ('get_script().resource_path.get_base_dir().path_join('
                      '"package_fixture.gd")')
        body = ('var fixture = load(' + expression + ')').encode()
        self.assertEqual(
            sources.resource_dependencies(body, 'tests/godot/test_admission.gd',
                                          allowed=prepare.SOURCE_FILES,
                                          declared_dynamic_loads=prepare.DECLARED_DYNAMIC_LOADS),
            ['tests/godot/package_fixture.gd'])
        for source_name, payload in (
                ('godot/scene_control.gd', body),
                ('tests/godot/test_admission.gd',
                 b'var bad = load(get_script().resource_path.path_join("package_fixture.gd"))'),
                ('tests/godot/test_admission.gd', b'var bad = preload(variable)'),
                ('tests/godot/test_admission.gd', b'var bad = load("res://tests/godot/other.gd")')):
            with self.subTest(source=source_name, payload=payload):
                with self.assertRaises(ValueError):
                    sources.resource_dependencies(
                        payload, source_name, allowed=prepare.SOURCE_FILES,
                        declared_dynamic_loads=prepare.DECLARED_DYNAMIC_LOADS)

    def test_stage_product_allocates_one_exclusive_instance_with_readback(self):
        root = self.product()
        target = self.instance()
        result = sources.stage_product(root, target)
        self.assertTrue(result['allocated'])
        self.assertFalse(result['launch_performed'])
        self.assertEqual(Path(result['project']), (target / 'godot').resolve())
        self.assertEqual(Path(result['python_root']), (target / 'scripts').resolve())
        self.assertEqual(Path(result['manifest']).read_text(encoding='utf-8'),
                         json.dumps(json.loads(Path(result['manifest']).read_text(encoding='utf-8')),
                                    ensure_ascii=False, indent=2) + '\n')
        manifest = json.loads(Path(result['manifest']).read_text(encoding='utf-8'))
        self.assertEqual(manifest['schema'], 'bgs-scene-godot-managed-stage/v1')
        self.assertEqual(set(manifest['product_modules']), set(sources.PRODUCT_SCRIPT_MODULES))
        self.assertEqual(set(manifest['godot_files']), set(self.closure(root)['blobs']) - set(sources.PRODUCT_SCRIPT_MODULES))
        for row in result['source_pins']:
            staged = target / row['path']
            self.assertEqual(staged.read_bytes(), (root / row['source']).read_bytes())
            self.assertEqual(row['bytes'], staged.stat().st_size)
        self.assertEqual(set(result['pins']),
                         set(manifest['godot_files']) | set(sources.PRODUCT_SCRIPT_MODULES)
                         | {sources.PRODUCT_REGISTRY})
        with self.assertRaises((ValueError, FileExistsError)):
            sources.stage_product(root, target)
        self.assertEqual(set(p.name for p in target.iterdir()), {'godot', 'scripts', 'manifest.json'})

    def test_stage_product_reports_integration_pending_without_allocation(self):
        for missing in ('scripts/godot_host.py', sources.PRODUCT_REGISTRY):
            with self.subTest(missing=missing):
                scripts = dict(SCRIPTS); registry = dict(REGISTRY)
                if missing in scripts:
                    del scripts[missing]
                else:
                    registry = {}
                root = self.product(scripts=scripts, registry=registry,
                                    parent=self.owner / ('pending-' + Path(missing).stem))
                target = self.instance('pending-' + Path(missing).stem)
                result = sources.stage_product(root, target)
                self.assertFalse(result['allocated'])
                self.assertIn(missing, result['integration_pending'])
                self.assertFalse(os.path.lexists(target))

    def test_pin_drift_and_dangling_pins_fail_before_allocation(self):
        root = self.product()
        closure = self.closure(root)
        expected = dict(closure['pins'])
        for name in (*sources.PRODUCT_SCRIPT_MODULES, sources.PRODUCT_REGISTRY):
            expected[name] = sources.source_pin((root / name).read_bytes())
        expected[sources.WORKER_SOURCE] = {'bytes': 1, 'sha256': '0' * 64}
        target = self.instance('drift')
        with self.assertRaises(ValueError):
            sources.stage_product(root, target, expected_source_pins=expected)
        self.assertFalse(os.path.lexists(target))
        dangling = dict(expected)
        dangling['scripts/not-a-module.py'] = {'bytes': 0, 'sha256': '0' * 64}
        with self.assertRaises(ValueError):
            sources.stage_product(root, self.instance('dangling'), expected_source_pins=dangling)

    def test_pinned_restage_matches_identical_source(self):
        root = self.product()
        first = sources.stage_product(root, self.instance('first'))
        expected = {name: {'bytes': row['bytes'], 'sha256': row['sha256']}
                    for name, row in first['pins'].items()}
        second = sources.stage_product(root, self.instance('second'), expected_source_pins=expected)
        self.assertEqual(first['pins'], second['pins'])
        self.assertEqual(Path(first['manifest']).name, Path(second['manifest']).name)

    def test_both_stagers_pin_the_current_worker_and_its_residency_sources(self):
        # The pre-residency stager is not a valid oracle for the current product.
        # Compare today's two consumers and verify against actual source bytes.
        owned = self.owner / 'tests'; owned.mkdir()
        test_stage = prepare.stage_tests(PRODUCT, owned, 'worker', suites=('worker_source',))
        managed = sources.stage_product(PRODUCT, self.instance('managed'))
        test_pins = {row['source']: row for row in test_stage['consumer_source_pins']['worker_source']}
        for name in ('scene_residency_capture.gd', 'scene_residency_package.gd', 'scene_cell_residency.gd'):
            key = 'godot/' + name
            expected = sources.source_pin((PRODUCT / key).read_bytes())
            for pin in (test_pins[key], managed['pins'][key]):
                self.assertEqual({k: pin[k] for k in expected}, expected)
        self.assertNotIn('godot/preview.json', test_pins)
        self.assertNotIn('godot/preview.json', managed['pins'])
        self.assertFalse(test_stage['launch_performed'])


if __name__ == '__main__':
    runner = unittest.TextTestRunner(verbosity=2)
    result = runner.run(unittest.defaultTestLoader.loadTestsFromTestCase(SourceStageTests))
    if not result.wasSuccessful():
        raise SystemExit(1)
