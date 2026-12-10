"""Verification-only Python call/import/open observer; never an OS file monitor.

No argument payloads, locals, return values, environment, DB contents or source
text are collected. Called filenames and module __file__ are measured, pinned
on first observation and checked again on collection. Builtin/frozen modules
and native extensions have explicit coverage limits. Importing is inert.
"""
import atexit
import ctypes
from ctypes import wintypes
import hashlib
import json
import os
from pathlib import Path
import stat
import sys
import sysconfig
import threading
import time

ACTIVE = None


def need(value, message):
    if not value:
        raise ValueError(message)


def safe_path(value):
    path = Path(value)
    need(path.is_absolute() and '..' not in path.parts, 'absolute nontraversing observation path required')
    for part in (*reversed(path.parents), path):
        if os.path.lexists(part):
            info = part.lstat()
            need(not stat.S_ISLNK(info.st_mode) and not getattr(info, 'st_file_attributes', 0) & 0x400,
                 'observation reparse path refused')
    return path


def file_pin(value):
    path = safe_path(value)
    before = path.stat()
    need(path.is_file() and before.st_size <= 512 * 1024 * 1024, 'bounded observation file required')
    digest = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(block)
    after = path.stat()
    need((before.st_size, before.st_mtime_ns, before.st_ino) ==
         (after.st_size, after.st_mtime_ns, after.st_ino), 'observed file changed during hash')
    return {'path': str(path), 'bytes': before.st_size, 'sha256': digest.hexdigest()}


def safe_argv(argv):
    """Record entry and flag shape, never unclassified argument values."""
    result = [str(argv[0])] if argv else []
    for value in argv[1:]:
        if value in ('start', 'status', '-B'):
            result.append(value)
        elif value.startswith('--'):
            result.append(value.split('=', 1)[0])
            if '=' in value:
                result.append('<redacted>')
        else:
            result.append('<redacted>')
    return result


def database_path(value):
    if not isinstance(value, (str, bytes, os.PathLike)):
        return False
    name = os.fsdecode(value).casefold().split('?', 1)[0]
    return any(name.endswith(suffix + tail) for suffix in ('.db', '.sqlite', '.sqlite3')
               for tail in ('', '-wal', '-shm', '-journal'))


class WindowsQueries:
    """Query/synchronize only. No termination, adoption, job or launch methods."""
    def __init__(self):
        need(os.name == 'nt', 'Windows identity observation required')
        self.k = ctypes.WinDLL('kernel32', use_last_error=True)
        # Only successful observations on handles this instance still retains.
        # Never populate this from a dispatch file, expected image or saved PID.
        self._captured = {}
        signatures = {
            'GetCurrentProcess': ([], wintypes.HANDLE),
            'GetProcessId': ([wintypes.HANDLE], wintypes.DWORD),
            'GetProcessTimes': ([wintypes.HANDLE, *([ctypes.POINTER(wintypes.FILETIME)] * 4)], wintypes.BOOL),
            'QueryFullProcessImageNameW': ([wintypes.HANDLE, wintypes.DWORD, wintypes.LPWSTR,
                                           ctypes.POINTER(wintypes.DWORD)], wintypes.BOOL),
            'OpenProcess': ([wintypes.DWORD, wintypes.BOOL, wintypes.DWORD], wintypes.HANDLE),
            'WaitForSingleObject': ([wintypes.HANDLE, wintypes.DWORD], wintypes.DWORD),
            'GetExitCodeProcess': ([wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD)], wintypes.BOOL),
            'CloseHandle': ([wintypes.HANDLE], wintypes.BOOL),
            'IsProcessInJob': ([wintypes.HANDLE, wintypes.HANDLE, ctypes.POINTER(wintypes.BOOL)], wintypes.BOOL),
        }
        for name, (args, result) in signatures.items():
            method = getattr(self.k, name); method.argtypes = args; method.restype = result

    @staticmethod
    def _key(handle):
        return handle.value if isinstance(handle, ctypes.c_void_p) else int(handle)

    @staticmethod
    def _checked(value):
        if not value:
            raise ctypes.WinError(ctypes.get_last_error())

    def _coordinates(self, handle):
        pid = self.k.GetProcessId(handle)
        self._checked(pid)
        times = [wintypes.FILETIME() for _ in range(4)]
        self._checked(self.k.GetProcessTimes(handle, *(ctypes.byref(t) for t in times)))
        return {'pid': int(pid), 'creation_time': (times[0].dwHighDateTime << 32) | times[0].dwLowDateTime}

    def _image(self, handle):
        size = wintypes.DWORD(32768); image = ctypes.create_unicode_buffer(size.value)
        self._checked(self.k.QueryFullProcessImageNameW(handle, 0, image, ctypes.byref(size)))
        need(0 < size.value < len(image) and image.value, 'invalid image query result')
        return image.value

    @staticmethod
    def _same_coordinates(current, original):
        need(all(current[key] == original[key] for key in ('pid', 'creation_time')),
             'retained query HANDLE PID/creation mismatch')

    def identity_observation(self, handle):
        """Independent test observation; image may be a prior successful capture.

        Coordinates, wait and signaled exit code are queried on this very HANDLE.
        A live image query failure remains an error. A first observation with an
        unavailable image cannot borrow an expected path or another observation.
        """
        if not hasattr(self, '_captured'):
            self._captured = {}
        key = self._key(handle)
        coordinates = self._coordinates(handle)
        original = self._captured.get(key)
        if original is not None:
            self._same_coordinates(coordinates, original)
        signaled = self.signaled(handle)
        queried = False; image_error = None
        if original is None or not signaled:
            queried = True
            try:
                image = self._image(handle)
            except OSError as error:
                # Only an observed exit transition permits prior image reuse.
                if original is None or not self.signaled(handle):
                    raise
                coordinates = self._coordinates(handle)
                self._same_coordinates(coordinates, original)
                signaled = True
                image_error = getattr(error, 'winerror', None)
            else:
                if original is None:
                    original = dict(coordinates, image=image)
                    self._captured[key] = dict(original)
                else:
                    need(image == original['image'], 'live image differs from original query capture')
                signaled = self.signaled(handle)
        code = self.exit_code(handle) if signaled else None
        return {'identity': dict(coordinates, image=original['image']),
                'signaled': signaled, 'exit_code': code,
                'coordinate_source': 'GetProcessId/GetProcessTimes on this retained query HANDLE',
                'image_source': 'initial_successful_query_on_this_retained_handle',
                'image_queried_this_observation': queried, 'image_query_error': image_error,
                'authority': 'query-only retained HANDLE; historical image is not a fresh post-exit query or product witness authority'}

    def identity(self, handle):
        return self.identity_observation(handle)['identity']

    def forget(self, handle):
        """Retire a borrowed Popen HANDLE capture without closing its owner's HANDLE."""
        getattr(self, '_captured', {}).pop(self._key(handle), None)

    def current(self):
        return self.identity(self.k.GetCurrentProcess())

    def in_job(self):
        member = wintypes.BOOL()
        need(self.k.IsProcessInJob(self.k.GetCurrentProcess(), None, ctypes.byref(member)), 'Job membership query failed')
        return bool(member.value)

    def open_target(self, expected):
        need(type(expected.get('pid')) is int and expected['pid'] > 0, 'created PID required')
        handle = self.k.OpenProcess(0x101000, False, expected['pid'])
        need(handle, 'query handle unavailable; cannot prove exit by absence')
        try:
            need(self.identity(handle) == expected, 'query identity differs from actual dispatch')
        except BaseException:
            self.close(handle)
            raise
        return handle

    def signaled(self, handle):
        value = self.k.WaitForSingleObject(handle, 0)
        need(value in (0, 258), 'query wait failed')
        return value == 0

    def exit_code(self, handle):
        need(self.signaled(handle), 'exit query before signal')
        code = wintypes.DWORD()
        need(self.k.GetExitCodeProcess(handle, ctypes.byref(code)), 'exit code query failed')
        return int(code.value)

    def close(self, handle):
        self.forget(handle)  # Even failed close must not license numeric HANDLE reuse.
        need(self.k.CloseHandle(handle), 'query handle close failed')


class Collector:
    def __init__(self, config):
        self.product = safe_path(config['product_root'])
        self.instance = safe_path(config['instance_root'])
        self.instrumentation = safe_path(config['observer_root'])
        self.actor = safe_path(config['actor_source'])
        self.output = safe_path(config['output_root'])
        need(self.output.is_dir(), 'existing owned observation directory required')
        self.queries = WindowsQueries()
        self.identity = self.queries.current()
        entry = safe_path(sys.argv[0])
        self.role = {'godot_managed.py': 'cli', 'godot_host.py': 'manager',
                     'godot_witness.py': 'witness', self.actor.name: 'session-client'}.get(entry.name)
        need(self.role is not None, 'observer enabled for an unexpected Python entry')
        self.entry = entry
        self.stdlib_roots = tuple(dict.fromkeys(Path(p).absolute() for p in
            (sysconfig.get_path('stdlib'), sysconfig.get_path('platstdlib'), str(Path(sys.base_prefix) / 'DLLs')) if p))
        self.local = threading.local()
        self.lock = threading.RLock()
        self.files = {}; self.calls = {}; self.imports = set(); self.nonfiles = set()
        self.db_events = set(); self.errors = set(); self.returns = set()
        self.active = False; self.finished = False; self.started_ns = time.time_ns()

    def category(self, path):
        if path == self.actor or path.is_relative_to(self.instrumentation):
            return 'verification-instrumentation'
        if ((path.is_relative_to(self.product / 'scripts') or path.is_relative_to(self.instance / 'scripts'))
                and path.suffix == '.py'):
            return 'product'
        if not any(part.casefold() in ('site-packages', 'dist-packages') for part in path.parts):
            if any(path.is_relative_to(root) for root in self.stdlib_roots):
                return 'standard-library'
        return 'external'

    def observe_file(self, filename, name, mechanism, declared_file=None):
        if not isinstance(filename, str) or not filename:
            return
        if filename.startswith('<'):
            self.nonfiles.add((filename, str(name)))
            return
        path = Path(filename).absolute()
        key = str(path)
        if key not in self.files:
            need(len(self.files) < 8192, 'observation unique-file bound exceeded')
            self.files[key] = {'pin': file_pin(path), 'category': self.category(path),
                               'names': set(), 'mechanisms': set(), 'declared_files': set()}
        row = self.files[key]
        row['names'].add(str(name)); row['mechanisms'].add(mechanism)
        if isinstance(declared_file, str):
            row['declared_files'].add(declared_file)

    def guarded_event(self, function):
        if not self.active or getattr(self.local, 'busy', False):
            return
        self.local.busy = True
        try:
            with self.lock:
                function()
        except Exception as error:
            self.errors.add(type(error).__name__)  # No arbitrary payload in errors.
        finally:
            self.local.busy = False

    def profile(self, frame, event, _arg):
        if event not in ('call', 'return'):
            return
        def record():
            filename = frame.f_code.co_filename
            if event == 'return':
                if frame.f_code.co_name in ('admission_context', 'source_closure', 'validated_witness_admission',
                                            'admit_inherited_handle', 'stage_product'):
                    self.returns.add((filename, frame.f_code.co_name))
                return
            name = frame.f_globals.get('__name__', '<unnamed>')
            self.observe_file(filename, name, 'python-call', frame.f_globals.get('__file__'))
            self.calls[filename] = self.calls.get(filename, 0) + 1
        self.guarded_event(record)

    def audit(self, event, args):
        def record():
            if event == 'import':
                name = args[0] if args and isinstance(args[0], str) else '<unknown>'
                self.imports.add(name)
                if len(args) > 1 and isinstance(args[1], str):
                    self.observe_file(args[1], name, 'import-audit')
            elif event == 'open' and args and database_path(args[0]):
                # Only a path fingerprint and classification, never DB values.
                self.db_events.add(('open-database-extension', hashlib.sha256(os.fsencode(args[0])).hexdigest()))
            elif event == 'sqlite3.connect':
                self.db_events.add(('sqlite3.connect', None))
        self.guarded_event(record)

    def modules(self):
        for name, module in tuple(sys.modules.items()):
            value = getattr(module, '__file__', None)
            if isinstance(value, str):
                self.observe_file(value, name, 'sys.modules.__file__', value)
            elif module is not None:
                self.nonfiles.add(('<builtin-or-frozen>', name))

    def start(self):
        need(sys.getprofile() is None and threading.getprofile() is None, 'existing profiler refused, not replaced')
        self.modules()  # Startup inventory is labelled, not represented as calls.
        self.active = True
        sys.addaudithook(self.audit)
        threading.setprofile(self.profile)
        sys.setprofile(self.profile)
        atexit.register(self.finish)
        return self

    def finish(self):
        if self.finished:
            return self.receipt
        hooks_intact = sys.getprofile() == self.profile and threading.getprofile() == self.profile
        # Product calls end before this explicit snapshot (actor) or atexit.
        self.active = False
        if sys.getprofile() == self.profile:
            sys.setprofile(None)
        if threading.getprofile() == self.profile:
            threading.setprofile(None)
        with self.lock:
            self.modules()
            rows = []
            for path, item in sorted(self.files.items()):
                unchanged = file_pin(path) == item['pin']
                if not unchanged:
                    self.errors.add('observed_source_changed')
                rows.append(dict(item, names=sorted(item['names']), mechanisms=sorted(item['mechanisms']),
                                 declared_files=sorted(item['declared_files']), unchanged_at_collection=unchanged,
                                 call_count=self.calls.get(path, 0)))
            record = dict(self.identity, schema='bgs-scene-python-origin-observation/v1', role=self.role,
                identity_scope='own-process PID/creation/image captured at observer initialization; collection is not process exit proof',
                observed_from_same_process=True, argv=safe_argv(sys.argv), argv_values_redacted=True,
                entry_pin=file_pin(self.entry), observer_pin=file_pin(Path(__file__).absolute()),
                staged_instance=str(self.instance), files=rows,
                import_names=sorted(self.imports), non_file_code=[list(x) for x in sorted(self.nonfiles)],
                returned_functions=[list(x) for x in sorted(self.returns)],
                database_access_observed=bool(self.db_events), database_events=sorted(self.db_events),
                started_ns=self.started_ns, collected_ns=time.time_ns(), hooks_intact=hooks_intact,
                errors=sorted(self.errors), observation_complete=hooks_intact and not self.errors,
                observation_scope='Python calls on instrumented threads, import audit, module snapshots, Python open/SQLite audit during this interval',
                limitations=['Not comprehensive OS file access; native extensions may perform unobserved IO.',
                    'Startup imports before sitecustomize are inventory only; atexit ordering is not process exit proof.',
                    'Future threading threads observed; pre-existing/native threads and dynamic filename provenance are not authenticated.',
                    'Verification instrumentation is present and is not a product dependency.'],
                standard_library_roots=[str(p) for p in self.stdlib_roots])
            path = self.output / f"{self.identity['pid']}-{self.identity['creation_time']}.json"
            raw = (json.dumps(record, ensure_ascii=True, allow_nan=False, indent=2) + '\n').encode()
            pending = path.with_suffix('.writing')
            with pending.open('xb') as stream:
                stream.write(raw); stream.flush(); os.fsync(stream.fileno())
            os.link(pending, path); pending.unlink()
            self.receipt = file_pin(path); self.finished = True
            return self.receipt


def start(config):
    global ACTIVE
    need(ACTIVE is None, 'observer already active')
    ACTIVE = Collector(config).start()
    return ACTIVE


def start_from_environment():
    path = safe_path(os.environ['BGS_SCENE_ORIGIN_CONFIG'])
    need(path.stat().st_size <= 65536, 'observer config bound')
    return start(json.loads(path.read_bytes()))
