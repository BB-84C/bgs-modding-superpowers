"""Shared lexical SOURCE closure, qualification and staging for the Godot consumer.

This is an ordinary product module (lane D). The test stager and the managed
entry both use it; it never imports ``tests/`` modules, RE research scripts or
OpenCode data.

The scanner is deliberately narrow: comments/quoted strings/identifiers and
punctuation only, plus the closed ``res://`` literal form. Computed loads are
unsupported unless the caller declares the exact token expression for that
source, and a worker's literal ``const DEPENDENCIES`` array is treated as a
declared consumer read roster. No regex, no directory crawl, no glob.

Public shapes (frozen by the managed-entry plan):

``source_closure(source, roots, *, allowed, declared_dependencies,
declared_dynamic_loads, expected_source_pins=None)`` returns::

    {
      'roots':        [root source names, in caller order],
      'allowed':      [full allowlist, caller order],
      'blobs':        {source name: exact bytes},
      'dependencies': {source name: [dependency source names, edge order]},
      'pins':         {source name: {'bytes': int, 'sha256': str}},
    }

``stage_product(product_root, instance_root, *, expected_source_pins=None)``
returns ``{'project', 'python_root', 'manifest', 'instance_root',
'source_pins', 'pins', 'godot_files', 'product_modules', 'registry',
'worker_dependencies', 'allocated', 'launch_performed'}`` once the complete
source qualification succeeded. If a planned product module or the runtime
registry has not been created yet (parallel lanes), it returns
``{'allocated': False, 'integration_pending': [...], ...}`` and creates nothing.
"""
import hashlib
import json
import os
from pathlib import Path
import stat

PROJECT_SOURCE = 'godot/project.godot'
WORKER_SOURCE = 'godot/scene_worker.gd'

# Worker/Godot closure roster. It is an allowlist, not a copy roster: only the
# reachable closure is ever acquired.
GODOT_FILES = ('godot/project.godot', 'godot/scene_import.gd',
               'godot/scene_package_validation.gd', 'godot/scene_json_admission.gd',
               'godot/bgs_preview.gdshader', 'godot/position_contrast.gdshaderinc',
               'godot/scene_capture_config.gd',
               'godot/scene_runtime.gd', 'godot/scene_draw_map.gd', 'godot/scene_control.gd',
               'godot/scene_worker.gd', 'godot/scene_session_io.gd',
               'godot/scene_residency_capture.gd', 'godot/scene_residency_package.gd',
               'godot/scene_cell_residency.gd', 'godot/signed_normal_texture.gd',
               'godot/scene_texture_upload.gd')
# Six ordinary product host/client modules plus the frozen runtime registry.
PRODUCT_SCRIPT_MODULES = ('scripts/godot_sources.py', 'scripts/godot_win32.py',
                          'scripts/godot_witness.py', 'scripts/godot_managed.py',
                          'scripts/godot_host.py', 'scripts/godot_session.py')
PRODUCT_REGISTRY = 'scripts/godot_runtime_profiles.json'
PRODUCT_ALLOWED = GODOT_FILES + PRODUCT_SCRIPT_MODULES + (PRODUCT_REGISTRY,)
WORKER_ROOTS = (PROJECT_SOURCE, WORKER_SOURCE)

# Runtime ``Shader.code`` reads and literal consumer pin loops are not preload
# calls; their explicit edges carry the same byte pins as lexical edges.
PRODUCT_DECLARED_DEPENDENCIES = {
    'godot/scene_import.gd': ('godot/bgs_preview.gdshader',),
    'godot/scene_runtime.gd': ('godot/bgs_preview.gdshader',),
}
# The worker writes this optional view preference into the staged project.
# It is neither a checked-in SOURCE dependency nor a loadable Godot resource.
PRODUCT_GENERATED_PATHS = {'godot/scene_runtime.gd': frozenset({'godot/preview.json'})}
MAX_SOURCE_BYTES = 256 * 1024
PROTECTED_PATH_NAMES = frozenset({'stock game', 'steamapps', 'my drive', 'dropbox',
                                  'onedrive', 'windows', 'program files', 'program files (x86)'})


def require(value, message):
    if not value:
        raise ValueError(message)


def windows_host():
    return os.name == 'nt'


def _safe_relative(name):
    return (isinstance(name, str) and bool(name) and not name.startswith('/')
            and '\\' not in name and ':' not in name
            and all(part not in ('', '.', '..') for part in name.split('/')))


def source_tokens(data, *, shader_includes=False):
    """Small lexical scanner: comments/quoted strings/identifiers/punctuation.

    Not a GDScript semantic parser. Triple-quoted documentation is ignored;
    computed load/preload is unsupported rather than guessed from substrings.
    """
    text = data.decode('utf-8', 'strict'); tokens = []; i = 0
    while i < len(text):
        if text[i].isspace(): i += 1; continue
        if shader_includes and text.startswith('#include ', i): i += len('#include '); continue
        if text[i] == '#' or text.startswith('//', i):
            end = text.find('\n', i); i = len(text) if end < 0 else end + 1; continue
        if text.startswith('/*', i):
            end = text.find('*/', i + 2); require(end >= 0, 'unterminated source comment'); i = end + 2; continue
        if text[i] not in ('"', "'"):
            if text[i].isalpha() or text[i] == '_':
                begin = i; i += 1
                while i < len(text) and (text[i].isalnum() or text[i] == '_'): i += 1
                tokens.append(('id', text[begin:i]))
            else: tokens.append(('punct', text[i])); i += 1
            continue
        quote = text[i]
        if text.startswith(quote * 3, i):
            i += 3
            while i < len(text) and not text.startswith(quote * 3, i):
                i += 2 if text[i] == '\\' else 1
            require(i < len(text), 'unterminated triple source string')
            i += 3; tokens.append(('documentation', '')); continue
        i += 1; value = []
        while i < len(text) and text[i] != quote:
            if text[i] == '\\':
                i += 1; require(i < len(text), 'unterminated source string escape')
                # Resource names use plain path literals. Do not silently turn
                # escaped separators/unicode into a different dependency path.
                value.append('\\')
            value.append(text[i]); i += 1
        require(i < len(text), 'unterminated source string'); i += 1
        tokens.append(('string', ''.join(value)))
    return tokens


def _map_literal(value):
    """Map one declared ``res://`` string to the project-relative source name."""
    if not value.startswith('res://') or value == 'res://':
        return None
    relative = value[6:]
    require(_safe_relative(relative) and '\\' not in relative and ':' not in relative,
            'unsafe literal resource dependency')
    return 'tests/' + relative[6:] if relative.startswith('tests/') else 'godot/' + relative


def resource_dependencies(data, source_name=None, *, allowed, declared_dynamic_loads=None):
    """Closed literal ``res://`` dependencies; no regex or dynamic-load guessing."""
    allowed = set(allowed)
    tokens = source_tokens(data, shader_includes=(source_name or '').endswith(('.gdshader', '.gdshaderinc'))); found = []
    for i, (kind, value) in enumerate(tokens):
        if kind == 'id' and value in ('load', 'preload') and tokens[i+1:i+2] == [('punct', '(')]:
            argument = tokens[i+2:i+4]
            literal = len(argument) == 2 and argument[0][0] == 'string' and argument[1] == ('punct', ')')
            if literal:
                require(argument[0][1].startswith('res://'), 'non-res resource load refused')
            else:
                depth = 1; end = i+2
                while end < len(tokens) and depth:
                    if tokens[end] == ('punct', '('): depth += 1
                    elif tokens[end] == ('punct', ')'): depth -= 1
                    end += 1
                require(depth == 0, 'unterminated computed resource load')
                approved = (declared_dynamic_loads or {}).get(source_name, {}) if value == 'load' else {}
                matches = [dependency for expression, dependency in approved.items()
                           if tokens[i+2:end-1] == source_tokens(expression.encode('utf-8'))]
                require(len(matches) == 1, 'computed resource load is not explicitly declared for this source')
                require(matches[0] in allowed, 'unrostered computed resource dependency: ' + matches[0])
                if matches[0] not in found: found.append(matches[0])
        if kind != 'string':
            continue
        source = _map_literal(value)
        if source is None:
            continue
        if (source in PRODUCT_GENERATED_PATHS.get(source_name, ()) and i >= 2 and
                tokens[i-2:i] == [('id', 'globalize_path'), ('punct', '(')] and
                tokens[i+1:i+2] == [('punct', ')')]):
            continue
        require(source in allowed, 'unrostered literal resource dependency: ' + value)
        if source not in found: found.append(source)
    return found


def declared_consumer_dependencies(data, source_name=None, *, allowed):
    """Narrow lexical read of a literal ``const DEPENDENCIES = [...]`` array.

    Entries are res-relative file names (the worker's actual pin loop). Any
    non-literal array is refused rather than guessed. A source without the
    constant contributes no declared edges.
    """
    allowed = set(allowed)
    tokens = source_tokens(data); found = []
    i = 0
    while i < len(tokens):
        if tokens[i] == ('id', 'const') and tokens[i+1:i+2] == [('id', 'DEPENDENCIES')]:
            j = i + 2
            require(j + 1 < len(tokens) and tokens[j] == ('punct', '=')
                    and tokens[j+1] == ('punct', '['), 'DEPENDENCIES must be a literal array')
            j += 2
            while True:
                require(j < len(tokens), 'unterminated DEPENDENCIES literal')
                kind, value = tokens[j]
                if kind == 'punct' and value == ']':
                    j += 1; break
                require(kind == 'string', 'DEPENDENCIES entries must be literal res-relative names')
                require(value and '/' not in value and '\\' not in value and ':' not in value
                        and value not in ('.', '..') and not value.startswith('/'),
                        'unsafe declared consumer dependency: ' + value)
                source = 'godot/' + value
                require(source in allowed, 'unrostered declared consumer dependency: ' + value)
                if source != source_name and source not in found:
                    found.append(source)
                j += 1
                if tokens[j:j+1] == [('punct', ',')]:
                    j += 1; continue
                require(tokens[j:j+1] == [('punct', ']')],
                        'DEPENDENCIES literal must be comma-separated names')
            # The literal must end the declaration; a continued expression
            # (e.g. ``[...] + extra``) is a computed roster, not a literal.
            following = tokens[j:j+1]
            if following:
                kind, value = following[0]
                starters = {'const', 'var', 'func', 'static', 'signal', 'enum',
                            'class_name', 'extends', 'onready', 'export'}
                require((kind == 'id' and value in starters) or (kind, value) in
                        {('punct', ';'), ('punct', '@')},
                        'DEPENDENCIES must be a self-contained literal array')
            i = j; continue
        i += 1
    return found


# Public compatibility alias for the single worker whose actual loop is pinned.
worker_declared_dependencies = declared_consumer_dependencies


def no_reparse(path):
    for part in [path, *path.parents]:
        if not os.path.lexists(part):
            continue
        info = part.lstat()
        require(not stat.S_ISLNK(info.st_mode) and not (getattr(info, 'st_file_attributes', 0) & 0x400),
                'reparse/symlink path refused: ' + str(part))


def read_source(path):
    no_reparse(path)
    require(path.is_file() and path.stat().st_size <= MAX_SOURCE_BYTES, 'missing/large source: ' + str(path))
    with path.open('rb') as stream: data = stream.read(MAX_SOURCE_BYTES + 1)
    require(len(data) <= MAX_SOURCE_BYTES, 'unexpectedly large source: ' + str(path))
    return data


def source_pin(data):
    return {'bytes': len(data), 'sha256': hashlib.sha256(data).hexdigest()}


def owned_path(path):
    """Local owned work only; known game/cloud/system locations are not scratch.

    This is a managed-local guard, not authentication of the caller or an OS
    sandbox. Existing reparse checks apply before any resolved-path comparison.
    """
    names = {part.casefold() for part in path.parts}
    require(not names.intersection(PROTECTED_PATH_NAMES),
            'protected game/cloud/system path is not an owned work root')
    for key in ('OneDrive', 'OneDriveConsumer', 'OneDriveCommercial'):
        value = os.environ.get(key)
        if value:
            require(not path.resolve().is_relative_to(Path(value).resolve()),
                    'cloud sync root is not owned scratch')


def _reject_shared_temp(path):
    for key in ('TEMP', 'TMP'):
        value = os.environ.get(key)
        if value:
            require(not Path(path).resolve().is_relative_to(Path(value).resolve()),
                    'system/shared temporary root is not an owned work root')


def _validated_allowed(allowed):
    rows = tuple(allowed)
    require(rows and len(set(rows)) == len(rows), 'explicit unique SOURCE allowlist required')
    for name in rows:
        require(_safe_relative(name), 'unsafe SOURCE allowlist entry: ' + str(name))
    return rows


def _validated_edges(mapping, allowed, label):
    result = {}
    for name, edges in (mapping or {}).items():
        require(name in allowed, 'unrostered ' + label + ' source: ' + str(name))
        rows = tuple(edges)
        require(len(set(rows)) == len(rows), 'duplicate ' + label + ' edge for ' + name)
        for edge in rows:
            require(edge in allowed, 'unrostered ' + label + ' dependency: ' + str(edge))
        result[name] = rows
    return result


def _validated_dynamic_loads(mapping, allowed):
    result = {}
    for name, approved in (mapping or {}).items():
        require(name in allowed, 'unrostered dynamic-load source: ' + str(name))
        require(isinstance(approved, dict), 'dynamic-load declarations must be a mapping')
        for expression, dependency in approved.items():
            require(isinstance(expression, str) and expression.strip(), 'empty dynamic-load expression')
            require(dependency in allowed, 'unrostered dynamic-load dependency: ' + str(dependency))
        result[name] = dict(approved)
    return result


def _check_expected_pins(expected, blobs):
    require(isinstance(expected, dict), 'expected source pins mapping required')
    require(set(expected) == set(blobs), 'source pins missing/dangling outside selected closure')
    for name, data in blobs.items():
        row = expected[name]
        require(isinstance(row, dict) and all(row.get(k) == v for k, v in source_pin(data).items()),
                'source pin drift: ' + name)


def pins_from_rows(rows, *, allowed):
    """Validate ``test-plan.json`` style rows into ``{source: {'bytes','sha256'}}``."""
    allowed = set(allowed)
    require(isinstance(rows, list), 'test-plan source_pins required')
    result = {}
    for row in rows:
        require(isinstance(row, dict) and row.get('source') in allowed, 'unknown source pin')
        name = row['source']
        require(name not in result, 'duplicate expected source pins')
        require(type(row.get('bytes')) is int and 0 <= row['bytes'] <= MAX_SOURCE_BYTES
                and isinstance(row.get('sha256'), str) and len(row['sha256']) == 64
                and all(c in '0123456789abcdef' for c in row['sha256']), 'invalid source pin')
        result[name] = row
    return result


def normalize_expected_pins(value, *, allowed):
    if value is None:
        return None
    if isinstance(value, list):
        return pins_from_rows(value, allowed=allowed)
    if isinstance(value, dict) and isinstance(value.get('source_pins'), list):
        return pins_from_rows(value['source_pins'], allowed=allowed)
    require(isinstance(value, dict), 'expected source pins mapping required')
    for name, row in value.items():
        require(name in allowed, 'unknown source pin')
        require(isinstance(row, dict), 'invalid source pin')
    return value


def source_closure(source, roots, *, allowed, declared_dependencies, declared_dynamic_loads,
                   expected_source_pins=None, scanner=None):
    """Read/validate the complete bounded graph before any staging allocation.

    ``scanner(data, source_name) -> [source names]`` may be injected so a caller
    that owns narrower fixture rules still shares this graph/qualification code.
    """
    source = Path(source)
    require(source.is_absolute() and '..' not in source.parts, 'absolute nontraversing source root required')
    require(source.is_dir(), 'existing product source root required')
    no_reparse(source)
    allowed = _validated_allowed(allowed)
    selected = tuple(roots)
    require(selected and len(set(selected)) == len(selected), 'explicit known unique roots required')
    for name in selected:
        require(name in allowed, 'unrostered SOURCE root: ' + str(name))
    declared_dependencies = _validated_edges(declared_dependencies, allowed, 'declared')
    declared_dynamic_loads = _validated_dynamic_loads(declared_dynamic_loads, allowed)
    expected = normalize_expected_pins(expected_source_pins, allowed=allowed)
    if scanner is None:
        def scanner(data, source_name):
            return resource_dependencies(data, source_name, allowed=allowed,
                                         declared_dynamic_loads=declared_dynamic_loads)
    blobs = {}; dependencies = {}
    def visit(name):
        require(name in allowed, 'unrostered SOURCE dependency: ' + name)
        if name in blobs: return
        data = read_source(source / name)
        blobs[name] = data
        literal = scanner(data, name)
        explicit = declared_dependencies.get(name, ())
        declared_reads = declared_consumer_dependencies(data, name, allowed=allowed)
        edges = list(dict.fromkeys([*literal, *explicit, *declared_reads]))
        dependencies[name] = edges
        for dependency in edges: visit(dependency)
    for root in selected: visit(root)
    if expected is not None:
        _check_expected_pins(expected, blobs)
    require(all(read_source(source / name) == data for name, data in blobs.items()),
            'source changed before staging allocation')
    return {'roots': list(selected), 'allowed': list(allowed), 'blobs': blobs,
            'dependencies': dependencies,
            'pins': {name: source_pin(data) for name, data in blobs.items()}}


def publish_blobs(destination_root, blobs, path_for):
    """Exclusive copy with readback; ``path_for(name)`` is the instance-relative path."""
    root = Path(destination_root).resolve(); pins = []
    for name, data in blobs.items():
        relative = path_for(name)
        require(_safe_relative(relative), 'unsafe staged relative path: ' + str(relative))
        destination = root / relative
        require(destination.resolve().is_relative_to(root), 'source copy escaped instance root')
        destination.parent.mkdir(parents=True, exist_ok=True)
        with destination.open('xb') as stream:
            stream.write(data)
        require(destination.read_bytes() == data, 'source copy readback mismatch')
        pins.append({'source': name, 'path': relative, 'bytes': len(data),
                     'sha256': hashlib.sha256(data).hexdigest()})
    return pins


def _validate_product_root(product_root):
    require(product_root.is_absolute() and '..' not in product_root.parts,
            'absolute nontraversing product root required')
    require(product_root.name == 'bgs-scene' and (product_root / PROJECT_SOURCE).is_file(),
            'wrong product source root')
    no_reparse(product_root)


def _validate_instance_root(product_root, instance_root):
    require(instance_root.is_absolute() and '..' not in instance_root.parts,
            'absolute nontraversing instance root required')
    require(instance_root != Path(instance_root.anchor) and
            instance_root.parent != Path(instance_root.anchor) and len(instance_root.parts) >= 3,
            'non-shallow new instance root required')
    require(instance_root.parent.is_dir(), 'existing instance parent directory required')
    require(not os.path.lexists(instance_root), 'new instance root required')
    require(not (instance_root / 'godot').exists(), 'instance already holds a staged product')
    no_reparse(instance_root.parent)
    owned_path(instance_root)
    _reject_shared_temp(instance_root)
    product = product_root.resolve()
    require(not instance_root.resolve().is_relative_to(product)
            and not product.is_relative_to(instance_root.resolve()),
            'instance root must not overlap product source')


def stage_product(product_root, instance_root, *, expected_source_pins=None):
    """Qualify every needed source, then exclusively allocate ``instance_root``.

    The Godot worker closure (project + worker + reachable product Godot files)
    and the six product host/client modules plus the frozen runtime registry are
    staged. ``tests/`` sources are never part of a product instance.
    """
    product_root = Path(product_root); instance_root = Path(instance_root)
    _validate_product_root(product_root)
    _validate_instance_root(product_root, instance_root)
    closure = source_closure(product_root, WORKER_ROOTS, allowed=PRODUCT_ALLOWED,
                             declared_dependencies=PRODUCT_DECLARED_DEPENDENCIES,
                             declared_dynamic_loads={}, expected_source_pins=None)
    planned = (*PRODUCT_SCRIPT_MODULES, PRODUCT_REGISTRY)
    blobs = dict(closure['blobs'])
    dependencies = dict(closure['dependencies'])
    missing = []
    for name in planned:
        if (product_root / name).is_file():
            blobs[name] = read_source(product_root / name)
            dependencies[name] = ()
        else:
            missing.append(name)
    if missing:
        return {'allocated': False, 'integration_pending': missing,
                'instance_root': str(instance_root), 'project': None, 'python_root': None,
                'manifest': None, 'source_pins': [], 'pins': {},
                'godot_files': list(closure['blobs']), 'product_modules': [],
                'registry': None, 'worker_dependencies': closure['dependencies'].get(WORKER_SOURCE, []),
                'launch_performed': False}
    pins_map = {name: source_pin(data) for name, data in blobs.items()}
    expected = normalize_expected_pins(expected_source_pins, allowed=PRODUCT_ALLOWED)
    if expected is not None:
        _check_expected_pins(expected, blobs)
    require(all(read_source(product_root / name) == data for name, data in blobs.items()),
            'source changed before instance allocation')
    instance_root.mkdir()  # All qualification finished above; this is the first side effect.
    godot_pins = publish_blobs(instance_root, closure['blobs'], lambda name: name)
    script_pins = publish_blobs(instance_root, {name: blobs[name] for name in planned}, lambda name: name)
    by_source = {row['source']: row for row in [*godot_pins, *script_pins]}
    manifest = {
        'schema': 'bgs-scene-godot-managed-stage/v1',
        'instance_root': str(instance_root.resolve()),
        'project': str((instance_root / 'godot').resolve()),
        'python_root': str((instance_root / 'scripts').resolve()),
        'worker_source': WORKER_SOURCE,
        'worker_dependencies': list(closure['dependencies'].get(WORKER_SOURCE, [])),
        'godot_files': list(closure['blobs']),
        'product_modules': list(PRODUCT_SCRIPT_MODULES),
        'registry': by_source[PRODUCT_REGISTRY],
        'source_pins': [by_source[name] for name in blobs],
        'pins': pins_map,
        'source_dependencies': {name: [by_source[edge] for edge in edges]
                                for name, edges in closure['dependencies'].items()},
        'declared_dependencies': {name: list(edges) for name, edges in
                                  _validated_edges(PRODUCT_DECLARED_DEPENDENCIES,
                                                   tuple(PRODUCT_ALLOWED), 'declared').items()},
        'dependency_scope': ('frozen worker closure; lexical res:// literals, literal '
                             'DEPENDENCIES consumer reads and explicit shader edges; '
                             'not general GDScript semantics'),
        'launch_performed': False,
    }
    manifest_path = instance_root / 'manifest.json'
    encoded = (json.dumps(manifest, ensure_ascii=False, indent=2) + '\n').encode('utf-8')
    with manifest_path.open('xb') as stream:
        stream.write(encoded)
    require(json.loads(manifest_path.read_bytes().decode('utf-8')) == manifest,
            'stage manifest readback mismatch')
    require(all(read_source(product_root / name) == data for name, data in blobs.items()),
            'source changed during staged publication')
    return {'project': manifest['project'], 'python_root': manifest['python_root'],
            'manifest': str(manifest_path), 'instance_root': manifest['instance_root'],
            'source_pins': manifest['source_pins'], 'pins': pins_map,
            'godot_files': manifest['godot_files'],
            'product_modules': manifest['product_modules'], 'registry': manifest['registry'],
            'worker_dependencies': manifest['worker_dependencies'],
            'allocated': True, 'launch_performed': False}
