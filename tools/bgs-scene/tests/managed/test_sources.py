"""Pure SOURCE-stage tests for the shared Godot closure module (lane D).

No Godot, native target, MCP, build, Git or supervised OS process is started.
Synthetic products match the producer shape (literal ``const DEPENDENCIES`` +
``res://`` preloads) and live only under the lane-owned scratch root:

    D:/RE/.opencode/artifacts/bgs-scene-managed-entry-20261117/lane-D/tmp

The real product SOURCE is read only for the actual worker-constant coverage
test and for old/new stager closure equivalence.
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
N2 = Path('D:/RE/.opencode/artifacts/bgs-scene-managed-entry-20261117')
OLD_STAGER_PATH = N2 / 'source-before' / 'tests' / 'godot' / 'prepare_tests.py'
MARKER_PARTS = ('lane-d', 'bgs-scene-managed-entry-20261117')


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
    base = Path(value) if value else N2 / 'lane-D' / 'tmp'
    if not base.is_absolute() or base == Path(base.anchor):
        raise SystemExit('absolute non-drive-root scratch required')
    resolved = base.resolve()
    folded = {part.casefold() for part in resolved.parts}
    if not all(marker in folded for marker in MARKER_PARTS):
        raise SystemExit('scratch must stay under N2/lane-D: ' + str(resolved))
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
                b'const DEPENDENCIES = ["scene_worker.gd","scene_session_io.gd","scene_control.gd",\n'
                b'\t"scene_runtime.gd","scene_capture_config.gd","scene_package_validation.gd",\n'
                b'\t"scene_json_admission.gd","bgs_preview.gdshader","project.godot"]\n')

GODOT = {
    'godot/project.godot': b'config_version=5\n',
    'godot/scene_package_validation.gd': b'extends RefCounted\n',
    'godot/scene_json_admission.gd': b'extends RefCounted\n',
    'godot/scene_capture_config.gd': b'extends RefCounted\n',
    'godot/scene_runtime.gd': b'const V = preload("res://scene_package_validation.gd")\n',
    'godot/scene_control.gd': b'const A = preload("res://scene_json_admission.gd")\n',
    'godot/scene_session_io.gd': b'const V = preload("res://scene_package_validation.gd")\n',
    'godot/bgs_preview.gdshader': b'shader_type spatial;\n',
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
        # Observed actual pin loop: nine entries (self + eight stored companions).
        self.assertEqual(len(names), 9)
        closure = self.closure(PRODUCT)
        required = {'godot/' + name for name in names}
        self.assertIn(sources.WORKER_SOURCE, required)
        for name in sorted(required):
            self.assertIn(name, closure['blobs'], 'actual declared read not staged: ' + name)
            self.assertEqual(closure['pins'][name], sources.source_pin((PRODUCT / name).read_bytes()))
        self.assertEqual(set(closure['dependencies'][sources.WORKER_SOURCE]),
                         required - {sources.WORKER_SOURCE})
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

    @unittest.skipUnless(OLD_STAGER_PATH.is_file(), 'saved old stager not available')
    def test_old_and_new_test_stager_have_equivalent_closure(self):
        old = _load('bgs_scene_old_prepare_tests', OLD_STAGER_PATH)
        suites = ('legacy', 'admission', 'capture_config')
        new_owner = self.owner / 'new-owner'; new_owner.mkdir()
        old_owner = self.owner / 'old-owner'; old_owner.mkdir()
        new_result = prepare.stage_tests(PRODUCT, new_owner, 'legacy', suites=suites)
        old_result = old.stage_tests(PRODUCT, old_owner, 'legacy', suites=suites)
        self.assertEqual(new_result['selected_suites'], old_result['selected_suites'])

        def rows(result):
            return [(row['source'], row['path'], row['bytes'], row['sha256'])
                    for row in result['source_pins']]
        self.assertEqual(rows(new_result), rows(old_result))
        self.assertEqual(new_result['source_roster'], old_result['source_roster'])
        self.assertEqual(new_result['declared_dependencies'], old_result['declared_dependencies'])
        self.assertEqual(new_result['declared_dynamic_loads'], old_result['declared_dynamic_loads'])
        self.assertEqual(new_result['source_dependencies'], old_result['source_dependencies'])
        for suite in suites:
            self.assertEqual(
                [(row['source'], row['path'], row['bytes'], row['sha256'])
                 for row in new_result['consumer_source_pins'][suite]],
                [(row['source'], row['path'], row['bytes'], row['sha256'])
                 for row in old_result['consumer_source_pins'][suite]])
        self.assertEqual(set(new_result['headless_suites']), set(old_result['headless_suites']))
        for suite, argv in new_result['headless_suites'].items():
            self.assertEqual(argv[argv.index('--script'):], old_result['headless_suites'][suite][
                old_result['headless_suites'][suite].index('--script'):])
        self.assertFalse(new_result['launch_performed'])


if __name__ == '__main__':
    runner = unittest.TextTestRunner(verbosity=2)
    result = runner.run(unittest.defaultTestLoader.loadTestsFromTestCase(SourceStageTests))
    if not result.wasSuccessful():
        raise SystemExit(1)
