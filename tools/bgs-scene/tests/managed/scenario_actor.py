"""Finite verification actor ROOT. MAIN alone launches it in the original Job.

This is not a product entry, renderer, plugin parser, acceptance curator or
cleanup service. It calls the short managed CLI and the unchanged SessionClient.
No native fallback, arbitrary PID kill, restart, replay or foreign adoption.
"""
import argparse
import copy
import hashlib
import importlib
import json
import math
import os
from pathlib import Path
import stat
import struct
import subprocess
import sys
import time


def need(value, message):
    if not value:
        raise ValueError(message)


def safe(value):
    path = Path(value)
    need(path.is_absolute() and '..' not in path.parts and not str(path).startswith(('//', '\\\\')),
         'ordinary absolute nontraversing path required')
    for part in (*reversed(path.parents), path):
        if os.path.lexists(part):
            info = part.lstat()
            need(not stat.S_ISLNK(info.st_mode) and not getattr(info, 'st_file_attributes', 0) & 0x400,
                 'reparse/link path refused')
    return path


def code_root(value):
    path = safe(value)
    # Research workspaces named RE are data-only, independent of drive letter.
    need(not any(p.casefold() == 're' for p in path.parts), 'research tree cannot supply executed SOURCE')
    need(any(path.parts[i:i+2] == ('.opencode', 'artifacts') for i in range(len(path.parts)-1)),
         'MAIN frozen artifact SOURCE required')
    return path


def owned(value):
    path = safe(value)
    forbidden = {'temp', 'appdata', 'windows', 'programdata', 'stock game', 'steamapps',
                 'my drive', 'dropbox', 'onedrive', 'google drive', '.git'}
    need(len(path.parts) >= 5 and not forbidden.intersection(p.casefold() for p in path.parts),
         'owned non-shallow non-system/non-game/non-cloud output required')
    need(any(path.parts[i:i+2] == ('.opencode', 'artifacts') for i in range(len(path.parts)-1)),
         'output must be under owned artifacts')
    for key in ('TEMP', 'TMP', 'TMPDIR', 'OneDrive', 'OneDriveConsumer', 'OneDriveCommercial'):
        if os.environ.get(key):
            protected = safe(os.environ[key])
            need(not path.is_relative_to(protected), 'configured shared output root refused')
    return path


def pin(value):
    path = safe(value); before = path.stat()
    need(path.is_file(), 'ordinary file required')
    digest = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(block)
    after = path.stat()
    need((before.st_size, before.st_mtime_ns, before.st_ino) ==
         (after.st_size, after.st_mtime_ns, after.st_ino), 'file changed during collection')
    return {'path': str(path), 'bytes': before.st_size, 'sha256': digest.hexdigest()}


def verify_pin(row, nonempty=False):
    need(type(row) is dict and set(row) == {'path', 'bytes', 'sha256'}, 'exact descriptor required')
    need(type(row['bytes']) is int and row['bytes'] >= (1 if nonempty else 0), 'invalid descriptor length')
    need(pin(row['path']) == row, 'descriptor byte mismatch')
    return row


def decode(raw):
    def pairs(items):
        result = {}
        for key, value in items:
            need(key not in result, 'duplicate JSON member'); result[key] = value
        return result
    def invalid(_):
        raise ValueError('nonfinite JSON')
    value = json.loads(raw, object_pairs_hook=pairs, parse_constant=invalid)
    json.dumps(value, allow_nan=False)  # Also catches overflowing JSON numbers.
    return value


def read(path, cap=16 * 1024 * 1024):
    path = safe(path)
    need(0 < path.stat().st_size <= cap, 'bounded JSON required')
    with path.open('rb') as stream:
        raw = stream.read(cap + 1)
    need(len(raw) <= cap, 'JSON grew past read bound')
    return decode(raw)


def encode(value):
    return (json.dumps(value, ensure_ascii=True, allow_nan=False, indent=2) + '\n').encode()


def put(path, value):
    path = safe(path)
    with path.open('xb') as stream:
        stream.write(encode(value)); stream.flush(); os.fsync(stream.fileno())
    return pin(path)


def f32(value):
    need(type(value) in (float, int) and math.isfinite(value), 'finite numeric value required')
    try:
        result = struct.unpack('<f', struct.pack('<f', value))[0]
    except (OverflowError, struct.error):
        raise ValueError('value outside finite f32') from None
    need(math.isfinite(result), 'value outside finite f32')
    return result


def state_equal(left, right):
    """Only adopted camera/matrix numeric fields; not generic pin/identity equality."""
    if type(left) is dict and type(right) is dict:
        return left.keys() == right.keys() and all(state_equal(left[k], right[k]) for k in left)
    if type(left) is list and type(right) is list:
        return len(left) == len(right) and all(state_equal(a, b) for a, b in zip(left, right))
    if type(left) in (int, float) and type(right) in (int, float):
        return f32(left) == f32(right)
    return type(left) is type(right) and left == right


def vector(value):
    need(type(value) is list and len(value) == 3, 'three-component delta required')
    return [f32(v) for v in value]


def changed_states(baseline, delta, target, placement_delta):
    need(type(delta) is dict and delta and set(delta) <= {'eye', 'look_at', 'up', 'span'}, 'camera delta fields')
    camera = copy.deepcopy(baseline['camera'])
    for key, value in delta.items():
        if key == 'span':
            camera[key] = f32(camera[key] + f32(value))
        else:
            camera[key] = [f32(a + b) for a, b in zip(vector(camera[key]), vector(value))]
    need(not state_equal(camera, baseline['camera']), 'camera delta has no f32 effect')
    need(target in baseline['placements'], 'explicit target not in actual state')
    matrix = list(baseline['placements'][target])
    need(len(matrix) == 16, 'actual source placement must have sixteen values')
    # Existing SceneIR uses row-major affine matrices with translation 3/7/11.
    for index, value in zip((3, 7, 11), vector(placement_delta)):
        matrix[index] = f32(matrix[index] + value)
    need(not state_equal(matrix, baseline['placements'][target]), 'placement delta has no f32 effect')
    return camera, matrix


def request_bytes(session_id, scene, sequence, op, payload):
    return encode({'schema': 'bgs-scene-godot-control/v1', 'session_id': session_id,
                   'sequence': sequence, 'request_id': f'actor-{sequence}-{op}',
                   'scene': scene, 'op': op, 'payload': payload})


def required_ready_sources(sources, worker_bytes, allowed):
    # D returns graph edges, deliberately excluding the declaring source itself.
    # The worker's actual pin loop includes itself, so retain that obligation.
    return {'godot/scene_worker.gd', *sources.declared_consumer_dependencies(
        worker_bytes, 'godot/scene_worker.gd', allowed=allowed)}


def validate_exit_layers(final, witness, child, worker_pid):
    need(final['completion'] == 'natural_job_zero' and final['job_zero_observed'] is True and
         final['forced_termination_requested'] is False and final['accounting']['active'] == 0 and
         final['root']['signaled'] is True and final['root']['exit_code'] == 0,
         'product did not naturally reach retained root0/Job ZERO')
    need(final['execution'] == {'budget_ms': None, 'terminate_owned_on_expiry': False}, 'ordinary product execution policy drift')
    need(witness['target_exit_verified'] is True and witness['exit_code'] == 0 and
         witness['terminated_anything'] is False and
         witness['authority'] == 'same-preopened-inherited-query-synchronize-handle' and
         all(witness['target'][k] == final['manager'][k] for k in ('pid', 'creation_time')),
         'product SAME-held manager witness is not qualified')
    need(child['child_exit_verified'] is True and child['child_exit_code'] == 0 and
         child['retained_exit_wait_signaled'] is True and child['retained_exit_code_readback_ok'] is True,
         'native retained child exit not confirmed')
    need(child['child_identity'] == child['child_identity_after_exit'] and
         child['child_identity']['pid'] == worker_pid, 'native child identity does not match actual ready')


def frozen_sources(product):
    manifest_path = product / 'verification-source.json'
    manifest = read(manifest_path)
    need(manifest['schema'] == 'managed-product-frozen/v1' and Path(manifest['product_root']) == product,
         'actual MAIN frozen manifest required')
    pins = {}
    for row in manifest['files']:
        relative = Path(row['source'])
        need(not relative.is_absolute() and '..' not in relative.parts and row['source'] not in pins,
             'invalid frozen source member')
        need(Path(row['pin']['path']) == product / relative, 'frozen source pin path mismatch')
        pins[row['source']] = verify_pin(row['pin'], nonempty=True)
    for name in ('tests/managed/scenario_actor.py', 'tests/managed/observer/sitecustomize.py',
                 'tests/managed/observer/origin_observer.py'):
        need(name in pins, 'MAIN extra_sources must include actor and both observer sources')
    need(Path(__file__).absolute() == product / 'tests/managed/scenario_actor.py', 'actor must execute reviewed frozen SOURCE')
    return pin(manifest_path), pins


class Actor:
    def __init__(self, args):
        need(os.name == 'nt', 'actor runtime requires Windows')
        self.args = args; self.phase = 'preflight'; self.evidence = []; self.steps = []
        self.dispatched = None; self.client = None; self.pending = None; self.closed = False
        self.handles = {}; self.cli_runs = []; self.collector = None
        self.work = owned(args.work_root); self.out = owned(args.out)
        need(self.work.is_dir() and not any(self.work.iterdir()), 'MAIN must supply an existing empty owned actor root')
        self.run_root = self.work.parent.parent
        need(self.work.name == 'actor' and self.work.parent.name == 'work' and
             self.out == self.run_root / 'views/actor-final.json' and self.out.parent.is_dir() and not self.out.exists(),
             'exact run/work/actor and run/views/actor-final.json required')

    def remaining(self):
        remaining = self.deadline - time.monotonic()
        if remaining <= 0:
            raise TimeoutError('explicit MAIN actor deadline expired; outer Job cleanup belongs to MAIN')
        return remaining

    def until(self, probe):
        while True:
            self.remaining()
            value = probe()
            if value is not None:
                return value
            time.sleep(min(self.poll_seconds, self.remaining()))

    def snapshot(self, path, label):
        """Small byte-identical original, never reserialize wire/source records."""
        path = safe(path); before = pin(path)
        need(before['bytes'] <= 16 * 1024 * 1024, 'snapshot is not a large-payload copy')
        raw = path.read_bytes()
        need(hashlib.sha256(raw).hexdigest() == before['sha256'] and len(raw) == before['bytes'], 'snapshot raced producer')
        destination = self.evidence_root / (label + '.json')
        with destination.open('xb') as stream:
            stream.write(raw)
        row = pin(destination)
        need(all(row[k] == before[k] for k in ('bytes', 'sha256')), 'snapshot drift')
        self.evidence.append(row)
        return row

    def prepare(self):
        need(os.name == 'nt', 'actor runtime requires Windows; no non-Windows filesystem setup')
        self.product = code_root(self.args.product_root)
        self.frozen_pin, self.source_pins = frozen_sources(self.product)
        self.scenario = read(self.args.scenario, 65536)
        required = {'schema', 'session_id', 'runtime_profile', 'camera_delta', 'target_instance',
                    'placement_delta', 'package_limits', 'control_limits', 'deadline_seconds',
                    'cli_timeout_seconds', 'poll_ms'}
        need(type(self.scenario) is dict and set(self.scenario) == required and
             self.scenario['schema'] == 'bgs-scene-managed-actor-scenario/v1', 'explicit exact scenario required')
        for key in ('deadline_seconds', 'cli_timeout_seconds', 'poll_ms'):
            need(type(self.scenario[key]) is int and self.scenario[key] > 0, 'MAIN must supply positive actor timing inputs')
        need(self.scenario['cli_timeout_seconds'] <= self.scenario['deadline_seconds'], 'CLI timeout exceeds actor deadline')
        self.deadline = time.monotonic() + self.scenario['deadline_seconds']
        self.poll_seconds = self.scenario['poll_ms'] / 1000
        self.inputs = {name: verify_pin(read(getattr(self.args, name + '_pin'), 65536), nonempty=True)
                       for name in ('native', 'runtime', 'scene', 'capture_config')}
        self.input_files = [pin(getattr(self.args, name + '_pin')) for name in self.inputs]
        self.input_files.extend([pin(self.args.scenario), pin(self.args.device)])
        self.instance = self.work / 'instance'
        self.observer_root = code_root(self.product / 'tests/managed/observer')
        # No side effects until every explicit input exists and its actual bytes match.
        for row in (*self.inputs.values(), *self.input_files):
            path = Path(row['path'])
            need(not path.is_relative_to(self.work) and path != self.out, 'input/output overlap')
        device = read(self.args.device, 65536)
        need(type(self.scenario['target_instance']) is str and self.scenario['target_instance'], 'explicit target instance required')
        need(type(self.scenario['camera_delta']) is dict and self.scenario['camera_delta'] and
             set(self.scenario['camera_delta']) <= {'eye', 'look_at', 'up', 'span'}, 'explicit camera delta required')
        for key, value in self.scenario['camera_delta'].items():
            f32(value) if key == 'span' else vector(value)
        vector(self.scenario['placement_delta'])
        self.request = {'schema': 'bgs-scene-managed-launch/v1', 'session_id': self.scenario['session_id'],
            'work_root': str(self.work), 'instance_root': str(self.instance), 'product_root': str(self.product),
            'native': self.inputs['native'], 'runtime': {'profile': self.scenario['runtime_profile'],
            'executable': self.inputs['runtime']}, 'scene': self.inputs['scene'],
            'capture_config': self.inputs['capture_config'], 'device': device,
            'package_limits': self.scenario['package_limits'], 'control_limits': self.scenario['control_limits'],
            'execution': {'budget_ms': None, 'terminate_owned_on_expiry': False}}
        self.session_id = self.request['session_id']
        self.evidence_root = self.work / 'evidence'; self.evidence_root.mkdir()
        self.origins_root = self.work / 'origins'; self.origins_root.mkdir()
        self.logs = self.work / 'logs'; self.logs.mkdir()
        for name in ('device', 'scenario', 'native_pin', 'runtime_pin', 'scene_pin', 'capture_config_pin'):
            self.snapshot(getattr(self.args, name), 'input-' + name)
        config = {'product_root': str(self.product), 'instance_root': str(self.instance),
                  'observer_root': str(self.observer_root), 'actor_source': str(Path(__file__).absolute()),
                  'output_root': str(self.origins_root)}
        config_path = self.work / 'observer-config.json'; put(config_path, config)
        need('origin_observer' not in sys.modules, 'unexpected preloaded instrumentation')
        sys.path.insert(0, str(self.observer_root))
        self.observer = importlib.import_module('origin_observer')
        need(Path(self.observer.__file__).absolute() == self.observer_root / 'origin_observer.py', 'observer origin drift')
        self.collector = self.observer.start(config)
        self.query = self.collector.queries
        self.actor_identity = self.query.current()
        need(self.query.in_job(), 'actor ROOT must already be in MAIN original external Job')
        need(not any(name.startswith('godot_') for name in sys.modules), 'preloaded product module refused')
        sys.path.insert(0, str(self.product / 'scripts'))
        self.managed = importlib.import_module('godot_managed')
        self.sources = importlib.import_module('godot_sources')
        self.session = importlib.import_module('godot_session')
        for module in (self.managed, self.sources, self.session):
            need(Path(module.__file__).parent == self.product / 'scripts', 'product __file__ outside frozen SOURCE')
        self.managed.validate_request(self.request, self.managed.load_registry())
        self.managed.validate_paths(self.request)
        self.managed.capture_subset(read(self.inputs['capture_config']['path']), device['kind'])
        closure = self.sources.source_closure(self.product, self.sources.WORKER_ROOTS +
            self.sources.PRODUCT_SCRIPT_MODULES + (self.sources.PRODUCT_REGISTRY,),
            allowed=self.sources.PRODUCT_ALLOWED, declared_dependencies=self.sources.PRODUCT_DECLARED_DEPENDENCIES,
            declared_dynamic_loads={})
        for name, row in closure['pins'].items():
            need(name in self.source_pins and all(row[k] == self.source_pins[name][k] for k in ('bytes', 'sha256')),
                 'consumer SOURCE not in MAIN frozen material')
        put(self.work / 'source-crosscheck.json', {'frozen': self.frozen_pin, 'consumer_pins': closure['pins'],
            'dependencies': closure['dependencies'], 'scope': 'static consumer closure, separate from dynamic origins'})
        self.request_path = self.work / 'launch-request.json'; put(self.request_path, self.request)
        self.env = {k: v for k, v in os.environ.items() if not k.upper().startswith('PYTHON') and
                    k != 'BGS_SCENE_ORIGIN_CONFIG'}
        self.env.update(PYTHONPATH=str(self.observer_root), PYTHONNOUSERSITE='1', PYTHONDONTWRITEBYTECODE='1',
                        PYTHONUTF8='1', BGS_SCENE_ORIGIN_CONFIG=str(config_path))

    def cli(self, command, *arguments):
        self.phase = 'cli-' + command
        index = len(self.cli_runs)
        stdout = self.logs / f'cli-{index:03d}.stdout.json'
        stderr = self.logs / f'cli-{index:03d}.stderr.log'
        argv = [sys.executable, '-B', str(self.product / 'scripts/godot_managed.py'), command, *map(str, arguments)]
        # Never capture pipes, communicate(), shell, detach/breakaway, or Popen's
        # context manager (its exit can wait indefinitely after a timeout).
        with stdout.open('xb') as out, stderr.open('xb') as err:
            process = subprocess.Popen(argv, cwd=self.work, env=self.env, stdin=subprocess.DEVNULL,
                stdout=out, stderr=err, creationflags=subprocess.CREATE_NO_WINDOW, close_fds=True)
            handle = int(process._handle)  # Borrowed; Popen alone owns its close.
            try:
                observation = self.query.identity_observation(handle)
                identity = observation['identity']
                row = {'command': command, 'identity': identity, 'identity_observation': observation, 'argv': argv,
                       'actor_identity': self.actor_identity, 'actor_job_membership_observed': self.query.in_job(),
                       'specific_original_job_authority': 'MAIN outer retained Job proof; this actor only queries membership',
                       'stdout_path': str(stdout), 'stderr_path': str(stderr)}
                self.cli_runs.append(row)
                try:
                    code = process.wait(timeout=min(self.scenario['cli_timeout_seconds'], self.remaining()))
                except subprocess.TimeoutExpired:
                    row['outcome'] = 'deadline_expired_no_termination_by_actor'
                    put(self.logs / f'cli-{index:03d}.dispatch.json', row)
                    raise TimeoutError('short product CLI exceeded explicit MAIN deadline; no PID cleanup attempted') from None
                exited = self.query.identity_observation(handle)
                need(exited['signaled'] is True and exited['exit_code'] == code and exited['identity'] == identity,
                     'short CLI retained exit identity/code mismatch')
                row.update(exit_code=code, signaled=True, exit_observation=exited, completed_ns=time.time_ns())
            finally:
                # Popen can close/reuse its numeric HANDLE outside WindowsQueries.
                self.query.forget(handle)
        row.update(stdout=pin(stdout), stderr=pin(stderr))
        put(self.logs / f'cli-{index:03d}.dispatch.json', row)
        need(code == 0, 'short product CLI failed; inspect original stdout/stderr')
        return read(stdout)

    def wait_ready(self):
        def probe():
            ready = self.instance / 'worker/ready.json'
            if ready.exists():
                try:
                    return self.managed.stable_json(ready)
                except (OSError, ValueError):
                    return None  # Producer writes ordinary local files, not atomic publication.
            if (self.instance / 'final.json').exists() or self.query.signaled(self.handles['manager']):
                raise RuntimeError('manager ended before ready; no workload success inferred')
            return None
        return self.until(probe)

    def exchange(self, op, payload, label):
        self.phase = label
        need(self.pending is None and not self.closed, 'no overlapping or replayed request')
        sequence = self.sequence
        raw = request_bytes(self.session_id, self.scene, sequence, op, payload)
        # Mark pending BEFORE publication: failure after a write never permits replay.
        self.pending = sequence
        self.client.submit(raw, sequence=sequence)
        result = self.until(lambda: self.response_or_pending(sequence))
        response = result['response']
        leaf = f'{sequence:08d}.json'
        self.snapshot(self.instance / 'worker/requests' / leaf, label + '-request')
        self.snapshot(self.instance / 'worker/responses' / leaf, label + '-response')
        self.sequence = int(response['next_sequence']); self.revision = int(response['state_revision'])
        self.pending = None
        self.steps.append({'label': label, 'operation': op, 'sequence': sequence,
                           'next_sequence': self.sequence, 'state_revision': self.revision,
                           'ok': response['ok']})
        need(response['ok'] is True, 'worker rejected request; original wire evidence retained')
        if op == 'session.close':
            self.closed = True
        return response['result']

    def response_or_pending(self, sequence):
        try:
            result = self.client.result(sequence)
        except (OSError, ValueError):
            if self.query.signaled(self.handles['manager']):
                raise
            return None  # Stable protocol validation must eventually succeed or deadline errors.
        if result['status'] == 'responded':
            return result
        if result.get('closed') or self.query.signaled(self.handles['manager']):
            raise RuntimeError('worker ended without the outstanding response')
        return None

    def apply(self, label, expected, **changes):
        result = self.exchange('state.apply', {'expected_state_revision': self.revision, **changes}, label)
        need(state_equal(result['adopted_state'], expected), 'actual adopted state differs from requested absolute state')

    def capture(self, label, expected):
        result = self.exchange('capture', {'expected_state_revision': self.revision}, label)
        need(state_equal(result['adopted_state'], expected), 'capture adopted state mismatch')
        capture = result['capture']
        need(int(capture['state_revision']) == self.revision and capture['scene'] == self.scene,
             'capture revision/scene mismatch')
        rows = {}
        for kind in ('png', 'raw'):
            original = capture[kind]
            relative = Path(original['path'])
            need(not relative.is_absolute() and '..' not in relative.parts, 'capture output escaped worker')
            row = {'path': str(self.instance / 'worker' / relative), 'bytes': int(original['bytes']),
                   'sha256': original['sha256']}
            rows[kind] = verify_pin(row, nonempty=True)
        self.captures.append({'label': label, 'sequence': self.steps[-1]['sequence'],
                              'state_revision': self.revision, 'files': rows})

    def source_ready_check(self, ready):
        need(ready['scene_pin']['sha256'] == self.inputs['scene']['sha256'], 'ready scene pin drift')
        manifest = read(self.instance / 'manifest.json')
        declared = {name: edges for name, edges in manifest['declared_dependencies'].items() if name in manifest['pins']}
        closed = self.sources.source_closure(self.instance, tuple(manifest['pins']), allowed=tuple(manifest['pins']),
            declared_dependencies=declared, declared_dynamic_loads={}, expected_source_pins=manifest['pins'])
        need(closed['pins'] == manifest['pins'], 'staged consumer closure drift')
        required = required_ready_sources(self.sources, (self.instance / 'godot/scene_worker.gd').read_bytes(),
                                          tuple(manifest['pins']))
        observed = ready['dependency_pins']
        need({'godot/' + name for name in observed} == set(required), 'ready omits actual consumer-required source')
        for name, descriptor in observed.items():
            actual = pin(self.instance / 'godot' / name)
            need(type(descriptor['bytes']) in (int, float) and not isinstance(descriptor['bytes'], bool) and
                 descriptor['bytes'] == actual['bytes'] and descriptor['sha256'] == actual['sha256'], 'actual GDScript pin drift')
        put(self.work / 'ready-source-crosscheck.json', {'required': sorted(required), 'ready_pins': observed,
            'manifest': pin(self.instance / 'manifest.json'), 'worker_pid': ready['worker_pid'],
            'scope': 'actual worker-reported GDScript reads and current staged file hashes, not Python call tracing'})

    def lifecycle(self):
        self.phase = 'wait-product-exits'
        # The query HANDLEs were opened after dispatch and identity checked. They
        # corroborate exit only; product's independent witness retains its own
        # preopened HANDLE. Neither layer is relabelled as the other.
        self.until(lambda: True if all(self.query.signaled(h) for h in self.handles.values()) else None)
        exits = {role: self.query.identity_observation(handle) for role, handle in self.handles.items()}
        need(all(value['signaled'] is True and value['exit_code'] == 0 for value in exits.values()),
             'manager/witness nonzero or unconfirmed OS exit')
        final_path = self.instance / 'final.json'
        witness_path = safe(self.dispatched['dispatch']['witness_output'])
        need(witness_path.parent == self.instance / 'logs', 'witness output outside created logs')
        final, witness = read(final_path), read(witness_path)
        child_path = self.instance / 'home/child-exited.json'; child = read(child_path)
        validate_exit_layers(final, witness, child, int(self.ready['worker_pid']))
        need(final['manager'] == self.dispatched['dispatch']['manager'], 'final manager differs from dispatch')
        native = read(self.instance / 'logs/native-result.json')
        native_identity = native['data']['job']['identity']
        need(native_identity['pid'] == final['root']['identity']['pid'] and
             native_identity['creation_time_filetime'] == final['root']['identity']['creation_time'],
             'native root does not join manager original root identity')
        probe = read(self.instance / 'home/environment-probe.json')
        need(native['ok'] is True and probe['ok'] is True, 'native run/environment probe was not successful')
        environment = probe['data']['actual_environment']
        need(probe['data']['variable_count'] == 13 and len(environment) == 13 and
             not any(key.upper().startswith('PYTHON') or key == 'BGS_SCENE_ORIGIN_CONFIG' for key in environment),
             'native actual thirteen-variable child environment unexpectedly carries Python instrumentation')
        journal = final['accounting']['journal']
        need(Path(journal['path']) == self.instance / 'logs/job.jsonl', 'Job journal path differs')
        verify_pin({key: journal[key] for key in ('path', 'bytes', 'sha256')}, nonempty=True)
        # Read real IOCP packets. No invented ZERO event or current-PID stand-in.
        with Path(journal['path']).open('rb') as stream:
            packets = [decode(line) for line in stream if line.strip()]
        need(len(packets) == final['event_count'] and any(type(p.get('message')) is int and p['message'] == 4
             and type(p.get('key')) is int and p['key'] == 1 for p in packets), 'actual product Job ZERO packet missing')
        return {'product_final': self.snapshot(final_path, 'product-final'),
                'product_witness': self.snapshot(witness_path, 'product-witness'),
                'native_child_exit': self.snapshot(child_path, 'native-child-exit'),
                'product_job_journal': pin(journal['path']),
                'query_exit_observations': {role: dict(value,
                    authority='query-only handle opened after and matched to actual dispatch; image is its prior capture, not product SAME-preopened witness')
                    for role, value in exits.items()}}

    def origins(self):
        actor_observation = self.collector.finish()
        identities = [(row['identity'], 'cli') for row in self.cli_runs]
        identities.extend((self.dispatched['dispatch'][role], role) for role in ('manager', 'witness'))
        identities.append((self.actor_identity, 'session-client'))
        processes = []; observation_pins = []
        for identity, role in identities:
            path = self.origins_root / f"{identity['pid']}-{identity['creation_time']}.json"
            value = read(path); observation_pins.append(pin(path))
            need(value['role'] == role and all(value[key] == identity[key] for key in ('pid', 'creation_time', 'image')),
                 'actual Python origin identity does not join dispatch/actor')
            need(value['observed_from_same_process'] is True and value['observation_complete'] is True and
                 value['database_access_observed'] is False, 'Python observation incomplete or database access observed')
            modules = []; standard = []; instrumentation = []
            for row in value['files']:
                verify_pin(row['pin'])
                category = row['category']
                if category == 'product':
                    path = Path(row['pin']['path'])
                    root = self.product if path.is_relative_to(self.product) else self.instance
                    relative = path.relative_to(root).as_posix()
                    need(relative in self.source_pins and all(row['pin'][k] == self.source_pins[relative][k]
                         for k in ('bytes', 'sha256')), 'observed product file not in frozen source closure')
                    modules.append({'name': path.stem, 'pin': row['pin'], 'actual_module_names': row['names'],
                                    'declared_files': row['declared_files'], 'call_count': row['call_count'],
                                    'mechanisms': row['mechanisms']})
                elif category == 'standard-library':
                    standard.append(row)
                elif category == 'verification-instrumentation':
                    instrumentation.append(row)
                else:
                    raise ValueError('unexpected external Python code/module; inspect original observation')
            expected = {'cli': 'godot_managed', 'manager': 'godot_host',
                        'witness': 'godot_witness', 'session-client': 'godot_session'}[role]
            need(any(m['name'] == expected and m['call_count'] > 0 for m in modules), 'role has no actual product call')
            processes.append(dict(identity, role=role, staged_instance=str(self.instance),
                observed_from_same_process=True, modules=modules, standard_library=standard,
                instrumentation=instrumentation, observation=observation_pins[-1], argv=value['argv'],
                product_return_events=value['returned_functions']))
        return put(self.work / 'module-origins.json', {
            'scope': 'actual-per-process-product-module-origins', 'processes': processes,
            'database_access_observed': False, 'observation_complete': True,
            'observation_completeness_scope': 'Complete collection of the declared Python observer interval and roles, NOT comprehensive OS file access',
            'limitations': ['Python audit does not observe every native/OS file read.',
                           'Pre-sitecustomize startup and post-collection teardown are not call-traced.',
                           'Observer and actor are explicitly separated verification instrumentation.',
                           'Native GDScript source pins are separate ready/source readbacks.'],
            'actor_observation': actor_observation, 'raw_observations': observation_pins,
            'frozen_source': self.frozen_pin,
            'identity_joins': {'cli': 'actual Popen retained HANDLE identity in cli_runs',
                'manager_and_witness': pin(self.instance / 'admission.json'),
                'session_client': self.actor_identity, 'native_worker_ready': pin(self.instance / 'worker/ready.json'),
                'native_worker_exit': pin(self.instance / 'home/child-exited.json')}})

    def run(self):
        self.prepare()
        self.dispatched = self.cli('start', '--request', self.request_path)
        need(self.dispatched['status'] == 'DISPATCHED' and self.dispatched['session_id'] == self.session_id and
             Path(self.dispatched['instance_root']) == self.instance, 'unexpected start receipt')
        for role in ('manager', 'witness'):
            self.handles[role] = self.query.open_target(self.dispatched['dispatch'][role])
        need(not self.query.signaled(self.handles['manager']), 'manager already exited after short CLI')
        self.cli('status', '--instance', self.instance, '--session-id', self.session_id)
        self.ready = self.wait_ready(); self.source_ready_check(self.ready)
        self.scene = self.ready['scene']; self.sequence = int(self.ready['next_sequence'])
        self.revision = int(self.ready['state_revision'])
        scene_input = read(self.inputs['scene']['path'], 64 * 1024 * 1024)
        need(self.scene == {'dataset_id': scene_input['dataset_id'], 'revision': scene_input['revision'],
                           'entry_sha256': self.inputs['scene']['sha256']}, 'ready scene identity differs from pinned input')
        self.snapshot(self.instance / 'worker/ready.json', 'ready')
        self.client = self.session.SessionClient(self.instance, self.instance / 'worker', self.session_id,
            self.scene, protected_paths=[self.product, *(Path(v['path']) for v in self.inputs.values())])
        baseline = copy.deepcopy(self.exchange('state.get', {}, 'get')['adopted_state'])
        need(state_equal(baseline, self.ready['initial_state']), 'get differs from actual initial state')
        target = self.scenario['target_instance']
        camera, placement = changed_states(baseline, self.scenario['camera_delta'], target, self.scenario['placement_delta'])
        self.captures = []
        self.capture('baseline', baseline)
        camera_state = copy.deepcopy(baseline); camera_state['camera'] = camera
        self.apply('camera-change', camera_state, camera=camera)
        self.capture('camera', camera_state)
        self.apply('camera-restore', baseline, camera=baseline['camera'])
        self.capture('camera-restored', baseline)
        target_state = copy.deepcopy(baseline); target_state['placements'][target] = placement
        self.apply('target-placement', target_state, placements={target: placement})
        self.capture('target', target_state)
        self.apply('target-restore', baseline, placements={target: baseline['placements'][target]})
        self.capture('all-restored', baseline)
        self.exchange('session.close', {}, 'close')
        layers = self.lifecycle()
        self.cli('status', '--instance', self.instance, '--session-id', self.session_id)
        for label, leaf in (('owner', 'owner.json'), ('admission', 'admission.json'), ('dispatch', 'dispatch.json'),
                            ('manifest', 'manifest.json'), ('startup', 'startup.json'), ('request', 'request.json'),
                            ('closed', 'worker/closed.json'), ('native-result', 'logs/native-result.json'),
                            ('witness-ack', 'logs/witness-admission.json'), ('witness-context', 'logs/witness-context.json'),
                            ('child-created', 'home/child-created.json'), ('environment-probe', 'home/environment-probe.json')):
            self.snapshot(self.instance / leaf, label)
        for row in (*self.inputs.values(), *self.input_files, *self.source_pins.values()):
            verify_pin(row, nonempty=True)
        module_origins = self.origins()
        self.remaining()
        return dict(schema='bgs-scene-managed-actor-final/v1', outcome='observed', whole_sequence_finished=True,
            product_witness_before_actor_exit=True, actor=self.actor_identity, collected_ns=time.time_ns(),
            control_evidence=self.evidence, module_origins=module_origins, **layers,
            captures=self.captures, steps=self.steps, cli_runs=self.cli_runs,
            frozen_source=self.frozen_pin, inputs=self.inputs, input_files=self.input_files,
            source_crosscheck=pin(self.work / 'source-crosscheck.json'),
            ready_source_crosscheck=pin(self.work / 'ready-source-crosscheck.json'),
            feature_acceptance=False, scope='Actor sequence and layered lifecycle readback; MAIN independently judges geometry, RID, pixels and overall acceptance')

    def fail(self, error):
        failed_phase = self.phase
        cleanup = 'no-close-without-qualified-session'
        # A still-pending operation makes the next sequence unknown. Never guess,
        # replay, overwrite, or use a saved PID to force an apparently graceful exit.
        if self.client is not None and self.pending is None and not self.closed:
            try:
                self.remaining()
                self.exchange('session.close', {}, 'error-graceful-close')
                cleanup = 'original-session-close-responded'
                self.lifecycle()
                cleanup = 'original-session-close-and-exits-observed'
            except Exception as close_error:
                cleanup = 'close-not-complete:' + type(close_error).__name__
        observation = None
        if self.collector is not None:
            try:
                observation = self.collector.finish()
            except Exception:
                pass
        return {'schema': 'bgs-scene-managed-actor-final/v1', 'outcome': 'error',
            'whole_sequence_finished': False, 'product_witness_before_actor_exit': False,
            'phase': failed_phase, 'error_type': type(error).__name__,
            'diagnostic': str(error) if type(error) is ValueError else 'operation failed; inspect original evidence',
            'control_evidence': self.evidence, 'steps': self.steps, 'cli_runs': self.cli_runs,
            'pending_sequence': self.pending, 'graceful_close': cleanup, 'actor_observation': observation,
            'cleanup_authority': 'MAIN original outer Job, never arbitrary PID termination by actor',
            'feature_acceptance': False}

    def release_queries(self):
        for handle in self.handles.values():
            self.query.close(handle)
        self.handles.clear()


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('product-root', 'native-pin', 'runtime-pin', 'scene-pin', 'capture-config-pin',
                 'device', 'scenario', 'work-root', 'out'):
        parser.add_argument('--' + name, required=True, type=Path)
    args = parser.parse_args(argv)
    actor = None
    try:
        actor = Actor(args)
        try:
            result = actor.run()
        except Exception as error:
            result = actor.fail(error)
        finally:
            actor.release_queries()
        put(actor.out, result)
        return 0 if result['whole_sequence_finished'] else 1
    except Exception as error:
        # Unsafe output roots are not allocated just to report a failure.
        print(json.dumps({'outcome': 'error', 'error_type': type(error).__name__,
                          'whole_sequence_finished': False}), file=sys.stderr)
        return 2


if __name__ == '__main__':
    raise SystemExit(main())
