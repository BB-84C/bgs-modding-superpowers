"""Development acceptance of the native CLI; Python never supplies runtime assets.

All arguments are explicit. The existing work-root must be owned by the caller.
This runner creates one unique child, preserves raw command evidence, and never
opens a desktop window. Pillow is an independent PNG decoder, not a CLI dependency.
"""
import argparse
import ctypes
from ctypes import wintypes
import hashlib
import json
import math
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import time
import uuid


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def save(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2), encoding='utf-8')


class Limits(ctypes.Structure):
    _fields_ = [('process_time', ctypes.c_int64), ('job_time', ctypes.c_int64), ('flags', wintypes.DWORD),
                ('min_ws', ctypes.c_size_t), ('max_ws', ctypes.c_size_t), ('active', wintypes.DWORD),
                ('affinity', ctypes.c_size_t), ('priority', wintypes.DWORD), ('scheduling', wintypes.DWORD)]


class Io(ctypes.Structure):
    _fields_ = [(n, ctypes.c_uint64) for n in ('r', 'w', 'o', 'rb', 'wb', 'ob')]


class Extended(ctypes.Structure):
    _fields_ = [('basic', Limits), ('io', Io), ('process_mem', ctypes.c_size_t), ('job_mem', ctypes.c_size_t),
                ('peak_process', ctypes.c_size_t), ('peak_job', ctypes.c_size_t)]


class Accounting(ctypes.Structure):
    _fields_ = [(n, ctypes.c_int64) for n in ('user', 'kernel', 'period_user', 'period_kernel')] + [
        (n, wintypes.DWORD) for n in ('faults', 'total_processes', 'active_processes', 'terminated')]


class ProcessEntry(ctypes.Structure):
    _fields_ = [('size',wintypes.DWORD),('usage',wintypes.DWORD),('pid',wintypes.DWORD),
        ('heap',ctypes.c_size_t),('module',wintypes.DWORD),('threads',wintypes.DWORD),
        ('parent',wintypes.DWORD),('priority',wintypes.LONG),('flags',wintypes.DWORD),('name',wintypes.WCHAR*260)]


def _toolhelp_owned_conhost(kernel,pid,denied):
    snapshot=kernel.CreateToolhelp32Snapshot(2,0)
    if snapshot==wintypes.HANDLE(-1).value:raise ctypes.WinError(ctypes.get_last_error())
    found=None
    try:
        entry=ProcessEntry();entry.size=ctypes.sizeof(entry)
        present=kernel.Process32FirstW(snapshot,ctypes.byref(entry))
        while present:
            if entry.pid==pid:found=entry.name;break
            present=kernel.Process32NextW(snapshot,ctypes.byref(entry))
        if not present:
            error=ctypes.get_last_error()
            if error!=18:raise ctypes.WinError(error) # ERROR_NO_MORE_FILES is not an identity.
    finally:kernel.CloseHandle(snapshot)
    assert denied==5 and found and found.casefold()=='conhost.exe', ('unidentified owned child',pid,denied,found)
    return {'pid':pid,'image':None,'basename':found,'query_error':denied,
            'authority':'Toolhelp image basename for this Job PID only; full path unavailable'}


def observe_owned_job_image(kernel,pid,retained_handles=None):
    """One exact PID already returned by this Job; never guess a vanished PID.

    Both process-open and full-image-query access denial use the same limited
    basename observation. Other errors fail closed. Full paths are not invented.
    """
    handle=kernel.OpenProcess(0x1000,False,pid)
    if not handle:
        denied=ctypes.get_last_error()
        if denied!=5:raise ctypes.WinError(denied)
        return _toolhelp_owned_conhost(kernel,pid,denied)
    try:
        size=wintypes.DWORD(32768);text=ctypes.create_unicode_buffer(size.value)
        if kernel.QueryFullProcessImageNameW(handle,0,text,ctypes.byref(size)):
            return {'pid':pid,'image':text.value}
        denied=ctypes.get_last_error() # Capture before CloseHandle changes last-error.
    finally:
        if retained_handles is None:kernel.CloseHandle(handle)
        else:retained_handles.append(handle) # Call owner closes in its finally, including query failure.
    if denied!=5:raise ctypes.WinError(denied)
    return _toolhelp_owned_conhost(kernel,pid,denied)


# WinSDK winnt.h JOB_OBJECT_MSG_*; notification delivery is not assumed complete.
JOB_ACTIVE_PROCESS_ZERO=4
JOB_NEW_PROCESS=6
JOB_EXIT_PROCESS=7
JOB_ABNORMAL_EXIT_PROCESS=8


class JobIdentityLedger:
    """One call/Job's observed instances, reconciled with cumulative accounting."""
    def __init__(self,root_pid,root_image,allowed_host,record,observe):
        self.root=root_pid;self.allowed=allowed_host.casefold();self.record=record;self.observe=observe
        self.new=set();self.errors=[];self.zero=False
        root={'pid':root_pid,'root':True,'identity':{'pid':root_pid,'image':root_image,
              'authority':'owned Popen process handle and requested executable'},'origin':'owned-root'}
        self.history={root_pid:root}
        record.update(observer_schema='owned-job-lifecycle-v1',job_identity_history=[root],
            identified_job_companions=[],identity_query_failures=[],job_events=[],lifecycle_identity_complete=False)

    def identify(self,pid,phase):
        row=self.history.setdefault(pid,{'pid':pid,'root':False,'identity':None,'origin':phase})
        if row['identity'] is not None:return
        row['identity_query_started_monotonic']=time.monotonic()
        try:
            identity=self.observe(pid);row['identity']=identity
            if identity.get('query_error'):
                self.record['identity_query_failures'].append({'pid':pid,'phase':phase,
                    'winerror':identity['query_error'],'fallback_succeeded':True,'authority':identity.get('authority')})
            full=identity.get('image')
            accepted=(full and full.casefold()==self.allowed) or (full is None and identity.get('query_error')==5 and
                identity.get('basename','').casefold()=='conhost.exe' and
                identity.get('authority')=='Toolhelp image basename for this Job PID only; full path unavailable')
            row['accepted_companion']=bool(accepted)
            if not accepted:self.errors.append({'pid':pid,'reason':'unexpected_job_image','identity':identity})
        except Exception as error:
            self.record['identity_query_failures'].append({'pid':pid,'phase':phase,'type':type(error).__name__,
                'winerror':getattr(error,'winerror',None),'message':str(error),'fallback_succeeded':False})
        row['identity_query_ended_monotonic']=time.monotonic()
        self.record['job_identity_history']=list(self.history.values())

    def pre_resume(self,pids,accounting):
        self.record['pre_resume_raw_job_pids']=list(pids);self.record['pre_resume_accounting']=accounting
        if self.root not in pids:self.errors.append({'reason':'assigned_root_missing_from_pre_resume_job'})
        for pid in pids:
            if pid!=self.root:self.identify(pid,'pre-resume')

    def event(self,message,pid,phase):
        self.record['job_events'].append({'message':message,'pid':pid,'phase':phase,'observed_monotonic':time.monotonic()})
        if message==JOB_NEW_PROCESS:
            self.zero=False # An earlier empty-Job observation is not terminal after a new admission.
            if not pid or pid in self.new:
                self.errors.append({'pid':pid,'reason':'invalid_or_duplicate_NEW_PROCESS_instance'});return
            self.new.add(pid)
            if pid!=self.root:self.identify(pid,phase+'-NEW_PROCESS')
            if pid in self.history:self.history[pid]['new_event_seen']=True
        elif message in (JOB_EXIT_PROCESS,JOB_ABNORMAL_EXIT_PROCESS):
            if pid not in self.history:
                self.history[pid]={'pid':pid,'root':False,'identity':None,'origin':'exit-without-identity'}
            self.history[pid]['exit_event']=message
        elif message==JOB_ACTIVE_PROCESS_ZERO:
            self.zero=True
            self.record['terminal_zero_fact']={'phase':phase,'meaning':'this Job empty; cleanup does not prove natural exits'}
        self.record['job_identity_history']=list(self.history.values())

    def post_exit(self,pids,accounting,observations):
        self.record['post_exit_raw_job_pids']=list(pids);self.record['post_exit_accounting']=accounting
        self.record['total_job_processes']=accounting['total_processes']
        self.record['active_job_processes_after_exit']=accounting['active_processes']
        self.record['remaining_job_images']=observations # Never substitute history for this actual observation.

    def finish(self,final,root_complete):
        companions=[r for p,r in self.history.items() if p!=self.root and r.get('accepted_companion')]
        unknown=[p for p,r in self.history.items() if p!=self.root and not r.get('accepted_companion')]
        missing_new=[r['pid'] for r in companions if r['pid'] not in self.new]
        complete=bool(root_complete and self.zero and final.get('active_processes')==0 and
            final.get('total_processes')==1+len(companions) and len(companions)<=1 and
            not unknown and not missing_new and not self.errors)
        self.record.update(identified_job_companions=companions,final_accounting=final,
            lifecycle_identity_complete=complete,lifecycle_errors=self.errors,
            unidentified_job_pids=unknown,companions_without_NEW_PROCESS=missing_new,
            job_active_process_zero_observed=self.zero)
        assert complete, ('owned Job identity/count lifecycle not closed',self.record)


class Runner:
    def __init__(self, work, exe):
        self.work, self.exe, self.records = work, exe, []
        (work / 'tmp').mkdir()
        self.env = dict(os.environ, TEMP=str(work/'tmp'), TMP=str(work/'tmp'),
                        PYTHONDONTWRITEBYTECODE='1', PYTHONUTF8='1')
        self.kernel = k = ctypes.WinDLL('kernel32', use_last_error=True)
        k.CreateJobObjectW.argtypes = [ctypes.c_void_p, wintypes.LPCWSTR]
        k.CreateJobObjectW.restype = wintypes.HANDLE
        k.SetInformationJobObject.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD]
        k.QueryInformationJobObject.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD, ctypes.c_void_p]
        k.AssignProcessToJobObject.argtypes = [wintypes.HANDLE, wintypes.HANDLE]
        k.CloseHandle.argtypes = [wintypes.HANDLE]
        k.TerminateJobObject.argtypes = [wintypes.HANDLE,wintypes.UINT]
        k.CreateIoCompletionPort.argtypes = [wintypes.HANDLE,wintypes.HANDLE,ctypes.c_size_t,wintypes.DWORD]
        k.CreateIoCompletionPort.restype = wintypes.HANDLE
        k.GetQueuedCompletionStatus.argtypes = [wintypes.HANDLE,ctypes.POINTER(wintypes.DWORD),
            ctypes.POINTER(ctypes.c_size_t),ctypes.POINTER(ctypes.c_void_p),wintypes.DWORD]
        k.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
        k.OpenProcess.restype = wintypes.HANDLE
        k.QueryFullProcessImageNameW.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.LPWSTR, ctypes.POINTER(wintypes.DWORD)]
        k.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD,wintypes.DWORD]
        k.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
        k.Process32FirstW.argtypes = [wintypes.HANDLE,ctypes.POINTER(ProcessEntry)]
        k.Process32NextW.argtypes = [wintypes.HANDLE,ctypes.POINTER(ProcessEntry)]
        self.nt = ctypes.WinDLL('ntdll')
        self.nt.NtResumeProcess.argtypes = [wintypes.HANDLE]
        self.nt.NtResumeProcess.restype = ctypes.c_long

    def _accounting(self,job):
        facts=Accounting()
        if not self.kernel.QueryInformationJobObject(job,1,ctypes.byref(facts),ctypes.sizeof(facts),None):
            raise ctypes.WinError(ctypes.get_last_error())
        return {'total_processes':facts.total_processes,'active_processes':facts.active_processes,
                'terminated_processes':facts.terminated}

    def _pids(self,job):
        class Pids(ctypes.Structure):
            _fields_=[('assigned',wintypes.DWORD),('count',wintypes.DWORD),('pids',ctypes.c_size_t*64)]
        facts=Pids()
        if not self.kernel.QueryInformationJobObject(job,3,ctypes.byref(facts),ctypes.sizeof(facts),None):
            raise ctypes.WinError(ctypes.get_last_error())
        assert facts.count<=64,'owned Job PID list truncated'
        return list(facts.pids[:facts.count])

    def _completion(self,port,timeout_ms,ledger,phase):
        message=wintypes.DWORD();key=ctypes.c_size_t();pid=ctypes.c_void_p()
        if not self.kernel.GetQueuedCompletionStatus(port,ctypes.byref(message),ctypes.byref(key),ctypes.byref(pid),timeout_ms):
            error=ctypes.get_last_error()
            if error==258:return False # WAIT_TIMEOUT is absence of a packet, not absence of a process.
            raise ctypes.WinError(error)
        assert key.value==1,'completion packet is not from this owned Job key'
        ledger.event(message.value,pid.value,phase)
        return True

    def call(self, label, arguments, error=None, exe=None, env=None):
        argv = [str(exe or self.exe), *map(str, arguments)]
        out, err = self.work/(label+'.stdout.json'), self.work/(label+'.stderr.log')
        info = Extended(); info.basic.flags = 0x2000
        proc=None;job=None;completion=None;ledger=None;assigned=False;retained=[];root_complete=False
        record = {'label': label, 'argv': argv, 'stdout': str(out), 'stderr': str(err), 'started': time.time()}
        self.records.append(record)
        try:
            job=self.kernel.CreateJobObjectW(None,None)
            if not job:raise ctypes.WinError(ctypes.get_last_error())
            completion=self.kernel.CreateIoCompletionPort(wintypes.HANDLE(-1),None,0,1)
            if not completion:raise ctypes.WinError(ctypes.get_last_error())
            if not self.kernel.SetInformationJobObject(job, 9, ctypes.byref(info), ctypes.sizeof(info)):
                raise ctypes.WinError(ctypes.get_last_error())
            class Port(ctypes.Structure):
                _fields_ = [('key',ctypes.c_void_p),('port',wintypes.HANDLE)]
            port = Port(1,completion)
            if not self.kernel.SetInformationJobObject(job,7,ctypes.byref(port),ctypes.sizeof(port)):
                raise ctypes.WinError(ctypes.get_last_error())
            with out.open('wb') as stdout, err.open('wb') as stderr:
                proc = subprocess.Popen(argv, cwd=self.work, env=env or self.env, stdin=subprocess.DEVNULL,
                    stdout=stdout, stderr=stderr, close_fds=True, creationflags=subprocess.CREATE_NO_WINDOW | 4)
                record['pid'] = proc.pid
                if not self.kernel.AssignProcessToJobObject(job, wintypes.HANDLE(proc._handle)):
                    failure=ctypes.get_last_error();proc.kill();proc.wait(timeout=10)
                    raise ctypes.WinError(failure)
                assigned=True
                ledger=JobIdentityLedger(proc.pid,argv[0],str(Path(os.environ['SystemRoot'])/'System32/conhost.exe'),record,
                    lambda pid:observe_owned_job_image(self.kernel,pid,retained))
                # Capture raw membership first. No disk writes on the live NEW_PROCESS path.
                record['pre_resume_raw_job_pids']=self._pids(job)
                ledger.pre_resume(record['pre_resume_raw_job_pids'],self._accounting(job))
                deadline=time.monotonic()+90 # Same command budget as the old bounded proc.wait.
                if self.nt.NtResumeProcess(wintypes.HANDLE(proc._handle)) < 0: raise RuntimeError('resume failed')
                while True:
                    remaining=deadline-time.monotonic()
                    if remaining<=0:raise subprocess.TimeoutExpired(argv,90)
                    exited=proc.poll() is not None
                    if self._completion(completion,0 if exited else max(1,int(remaining*1000)),ledger,
                            'root-exited-queue-drain' if exited else 'runtime-root-active-at-wait-start'):
                        continue
                    if proc.poll() is not None:break
                    raise subprocess.TimeoutExpired(argv,90)
                record['exit_code']=proc.wait(timeout=max(.001,deadline-time.monotonic()));root_complete=True
            record['post_exit_raw_job_pids']=self._pids(job)
            post_accounting=self._accounting(job);observations=[]
            record['remaining_job_images']=observations
            for pid in record['post_exit_raw_job_pids']:
                try:observations.append(observe_owned_job_image(self.kernel,pid))
                except Exception as failure:
                    row={'pid':pid,'image':None,'status':'unavailable','type':type(failure).__name__,
                         'winerror':getattr(failure,'winerror',None),'message':str(failure)}
                    observations.append(row)
                    record['identity_query_failures'].append(dict(row,phase='post-exit'))
            ledger.post_exit(record['post_exit_raw_job_pids'],post_accounting,observations)
        finally:
            try:
                if job and assigned:
                    record['before_cleanup_accounting']=self._accounting(job)
                    record['explicit_job_cleanup_requested']=True
                    terminated=bool(self.kernel.TerminateJobObject(job,1))
                    record['terminate_job_result']={'ok':terminated,'winerror':0 if terminated else ctypes.get_last_error()}
                    deadline=time.monotonic()+10
                    while ledger is not None and not ledger.zero and time.monotonic()<deadline:
                        if not self._completion(completion,max(1,int((deadline-time.monotonic())*1000)),ledger,'cleanup'):break
                    if proc is not None and proc.poll() is None:proc.wait(timeout=10)
                    final=self._accounting(job) # Query before closing the Job, after terminal ZERO.
                    if ledger is not None:ledger.finish(final,root_complete)
                elif proc is not None and proc.poll() is None:
                    proc.kill();proc.wait(timeout=10) # Exact owned suspended child on setup failure.
            finally:
                try:
                    for handle in retained:self.kernel.CloseHandle(handle)
                    record['retained_query_handles_closed']=len(retained)
                    if proc is not None and proc.poll() is None:
                        if job:self.kernel.CloseHandle(job);job=None
                        proc.wait(timeout=10)
                finally:
                    if proc is not None:
                        close=getattr(proc._handle,'Close',None)
                        if close is not None:close()
                    if job:self.kernel.CloseHandle(job)
                    if completion:self.kernel.CloseHandle(completion)
                    record['owned_job_closed'] = True
                    record['ended'] = time.time()
                    save(self.work/'commands.json', self.records)
        assert err.read_bytes() == b'', (label, 'unexpected stderr')
        # json.loads rejects trailing envelopes; reject NaN/Infinity as well.
        doc = json.loads(out.read_text(encoding='utf-8'), parse_constant=lambda x: (_ for _ in ()).throw(ValueError(x)))
        assert set(doc) == {'ok', 'tool', 'command', 'data', 'error'} and doc['tool'] == 'bgs-scene'
        assert doc['ok'] is (error is None) and (record['exit_code'] == 0) is (error is None), (label, doc)
        if error:
            allowed = (error,) if isinstance(error, str) else error
            assert doc['data'] is None and doc['error']['code'] in allowed, (label, doc)
        else:
            assert doc['error'] is None
        return doc['data'] if error is None else doc


def capability_assertions(data):
    assert 'inspect' in data['commands'] and 'render-asset' in data['commands'], 'native inspect/render not wired'
    assert data['games'] == ['fallout4','skyrim-se-classic','skyrim-ng'] and data['providers'] == ['frozen-root']
    assert data['planned_games'] == ['starfield']
    assert data['graphics_device_created'] is False


def source_hashes(root):
    return {p.relative_to(root).as_posix(): digest(p) for p in sorted(root.rglob('*')) if p.is_file()}


def matvec(m, p):
    v = [*p, 1]
    return [sum(m[4*r+c]*v[c] for c in range(4)) for r in range(4)]


def subtract(a, b):
    return [x-y for x,y in zip(a,b)]


def dot(a, b):
    return sum(x*y for x,y in zip(a,b))


def cross(a, b):
    return [a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]]


def world_determinant(world):
    rows = [world[4*i:4*i+3] for i in range(3)]
    return dot(rows[0],cross(rows[1],rows[2]))


def camera_basis(camera):
    # Independent of renderer matrices/front_face metadata. Orthographic eye is
    # on -forward; source front is the side pointed to by the index cross product.
    yaw,pitch = math.radians(camera['yaw_degrees']),math.radians(camera['pitch_degrees'])
    return ((math.cos(yaw),math.sin(yaw),0),
            (-math.sin(yaw)*math.sin(pitch),math.cos(yaw)*math.sin(pitch),math.cos(pitch)),
            (-math.sin(yaw)*math.cos(pitch),math.cos(yaw)*math.cos(pitch),-math.sin(pitch)))


def frame_readback(directory):
    from PIL import Image
    meta = json.loads((directory/'frame.json').read_text(encoding='utf-8'))
    raw = (directory/'frame.rgba8').read_bytes()
    with Image.open(directory/'frame.png') as image:
        assert image.convert('RGBA').tobytes() == raw, 'independent PNG decode differs from raw'
        width, height = image.size
    assert len(raw) == width*height*4 and all(raw[i] == 255 for i in range(3, len(raw), 4))
    for item in meta['outputs'].values():
        p = directory/item['path']
        assert p.stat().st_size == item['size_bytes'] and digest(p) == item['sha256']
    for s in meta['native_sidecars']:
        for key in ('vertices', 'indices'):
            desc = s[key]; p = directory/desc['path']
            assert p.stat().st_size == desc['size_bytes'] and digest(p) == desc['sha256']
        vertices = list(struct.iter_unpack('<5f', (directory/s['vertices']['path']).read_bytes()))
        indices = [v[0] for v in struct.iter_unpack('<I', (directory/s['indices']['path']).read_bytes())]
        surface = next(x for x in meta['asset']['surfaces'] if x['block_index'] == s['block_index'])
        assert [list(v[:3]) for v in vertices] == surface['positions']
        assert [list(v[3:]) for v in vertices] == surface['uvs'] and indices == surface['indices']
        assert len(vertices) == s['vertices']['count'] and len(indices) == s['indices']['count']
    rendering = meta['render']
    assert rendering['device']['software_adapter'] and rendering['device']['driver_type'] == 'D3D_DRIVER_TYPE_WARP'
    assert rendering['audit']['own_top_level_windows']['count'] == 0
    assert rendering['audit']['forbidden_application_modules'] == [] and rendering['audit']['warp_module_loaded']
    audit = meta['native_process']
    assert audit['own_top_level_windows'] == 0 and audit['graphics_device_created']
    assert audit['image_sha256'] == digest(audit['image'])
    for module in audit['modules']:
        assert module['sha256'] == digest(module['path'])
        name = Path(module['path']).name.lower()
        if name.endswith('.dll'):
            assert not name.startswith(('python', 'qt', 'nvapi', 'nvngx'))
            assert name not in ('creationkit.dll', 'fallout4.dll', 'starfield.dll', 'skyrimse.dll')
    return meta, raw, width, height


def coverage_samples(meta, raw, width, height):
    """Independent orthographic triangle coverage/depth/UV at pixel centers.

    Skip edges to avoid D3D fixed-point rasterization ties. Source triangles,
    world matrices and camera matrices remain independent observable inputs.
    """
    cam = meta['render']['camera']; triangles = []; projected = []
    right,up,forward = camera_basis(cam)
    toward_eye = [-v for v in forward]
    retained = []; rejected = []; visible_counts = {}
    for surface in meta['asset']['surfaces']:
        world = surface['world_matrix']
        assert world_determinant(world)>0, 'mirrored world source-front semantics are outside this acceptance scope'
        points = [matvec(world, p)[:3] for p in surface['positions']]
        for p in points:
            d = [p[i]-cam['target'][i] for i in range(3)]
            c = matvec(cam['view_clip_matrix'], p)
            xy = (width*(c[0]+1)/2, height*(1-c[1])/2, c[2])
            independent = (width/2+sum(a*b for a,b in zip(right,d))*height/cam['vertical_span'],
                           height/2-sum(a*b for a,b in zip(up,d))*height/cam['vertical_span'])
            assert max(abs(xy[i]-independent[i]) for i in range(2)) < .002
            projected.append(xy)
        local = projected[-len(points):]
        for at in range(0, len(surface['indices']), 3):
            ids = surface['indices'][at:at+3]
            a,b,c = [points[i] for i in ids]
            source_normal = cross(subtract(b,a),subtract(c,a))
            facing = dot(source_normal,toward_eye)
            label = str(surface['block_index'])+':'+str(at//3)
            # Signed screen area is used below only for interpolation, never to
            # copy the rasterizer's chosen front-face setting into the oracle.
            if not surface['material']['two_sided'] and facing<=0:
                rejected.append(label); continue
            retained.append(label)
            triangles.append(([local[i] for i in ids], [surface['uvs'][i] for i in ids], surface,label))
    samples = {}; tested = inside_count = 0
    for y in range(2, height, 5):
        for x in range(2, width, 5):
            hits = []; boundary = False
            for xyz, uv, surface,label in triangles:
                (ax, ay, az), (bx, by, bz), (cx, cy, cz) = xyz
                den = (by-cy)*(ax-cx)+(cx-bx)*(ay-cy)
                if abs(den) < 1e-7: continue
                a = ((by-cy)*(x+.5-cx)+(cx-bx)*(y+.5-cy))/den
                b = ((cy-ay)*(x+.5-cx)+(ax-cx)*(y+.5-cy))/den; c = 1-a-b
                if min(a,b,c) >= -.01 and min(a,b,c) < .01: boundary = True
                if min(a,b,c) >= 0:
                    hits.append((a*az+b*bz+c*cz, [a*uv[0][i]+b*uv[1][i]+c*uv[2][i] for i in range(2)], surface,label))
            if boundary: continue
            rgb = raw[(y*width+x)*4:(y*width+x)*4+3]
            assert bool(any(rgb)) == bool(hits), ('projected coverage', x, y, list(rgb))
            tested += 1
            if hits:
                inside_count += 1
                # LESS_EQUAL: later draw wins at an exact depth tie.
                nearest = min(enumerate(hits), key=lambda z: (z[1][0], -z[0]))[1]
                samples[(x,y)] = (nearest[1], nearest[2], list(rgb))
                visible_counts[nearest[3]] = visible_counts.get(nearest[3],0)+1
    assert tested > 1000 and inside_count > 100
    bounds = [min(p[0] for p in projected), min(p[1] for p in projected),
              max(p[0] for p in projected), max(p[1] for p in projected)]
    return samples, {'tested': tested, 'inside': inside_count, 'projected_bounds': bounds,
                     'surface_count': len(meta['asset']['surfaces']),
                     'retained_source_front_triangles':retained,'rejected_source_back_triangles':rejected,
                     'visible_triangle_sample_counts':visible_counts}


def source_front_proof(meta, fields):
    """Qualify this original FO4 fixture's index front from RAW authored normals.

    The descriptor selects u8 xyz normals; the fourth byte is bitangentY.
    No Starfield packed-normal rule or renderer front_face metadata is used.
    """
    raw = Path(meta['asset']['nif']['physical_path']).read_bytes()
    assert hashlib.sha256(raw).hexdigest()==meta['asset']['nif']['sha256']
    toward_eye = [-v for v in camera_basis(meta['render']['camera'])[2]]
    cosines = []; front = []; back = []; vertical_planes = {}; descriptors = []
    for surface in meta['asset']['surfaces']:
        shape = next(s for s in fields['shapes'] if s['block']==surface['block_index'])
        desc = struct.unpack_from('<Q',raw,shape['descriptor']['offset'])[0]
        stride = (desc&15)*4; normal_offset = (desc>>(4*3+2))&0x3c
        assert desc>>44 & 8 and normal_offset==shape['descriptor']['offsets']['normal']==12
        assert stride==shape['descriptor']['stride'] and normal_offset+3<=stride
        determinant = world_determinant(surface['world_matrix'])
        assert math.isclose(determinant,1,abs_tol=1e-6), 'original fixture must have positive unit determinant'
        descriptors.append({'block':surface['block_index'],'normal_offset':normal_offset,'stride':stride,'world_determinant':determinant})
        normals = [[v/255*2-1 for v in raw[shape['vertex_data_offset']+i*stride+normal_offset:
                                              shape['vertex_data_offset']+i*stride+normal_offset+3]]
                   for i in range(shape['vertices'])]
        assert surface['indices']==list(struct.unpack_from('<'+'H'*(shape['triangles']*3),raw,shape['index_data_offset']))
        world_points = [matvec(surface['world_matrix'],p)[:3] for p in surface['positions']]
        for at in range(0,len(surface['indices']),3):
            ids = surface['indices'][at:at+3]
            a,b,c = [surface['positions'][i] for i in ids]
            normal = cross(subtract(b,a),subtract(c,a)); magnitude = math.sqrt(dot(normal,normal))
            assert magnitude>0
            for i in ids:
                cosine = dot(normal,normals[i])/(magnitude*math.sqrt(dot(normals[i],normals[i])))
                assert cosine>0, 'source indices disagree with authored u8 normal'
                cosines.append(cosine)
            a,b,c = [world_points[i] for i in ids]
            world_cross = cross(subtract(b,a),subtract(c,a))
            facing = dot(world_cross,toward_eye)>0
            label = str(surface['block_index'])+':'+str(at//3)
            (front if facing else back).append(label)
            # Derive the two major vertical walls from original geometry area,
            # not from an expected screenshot bbox or a hardcoded PNG hash.
            for axis in (0,1):
                if a[axis]==b[axis]==c[axis] and abs(world_cross[2])<1e-8:
                    key = (surface['block_index'],axis,a[axis])
                    plane = vertical_planes.setdefault(key,{'area':0,'triangles':[],'all_face_camera':True})
                    plane['area']+=math.sqrt(dot(world_cross,world_cross))/2
                    plane['triangles'].append(label); plane['all_face_camera'] &= facing
    assert len(front)==16 and len(back)==16 and len(cosines)==96, 'qualified original source-front population changed'
    walls = sorted(vertical_planes.items(),key=lambda item:item[1]['area'],reverse=True)[:2]
    assert len(walls)==2 and {key[1] for key,plane in walls}=={0,1}
    assert all(plane['all_face_camera'] and plane['area']>0 for key,plane in walls)
    return {'packing':'u8_xyz /255*2-1; not SF 10-bit','descriptors':descriptors,
        'cross_normal_cosine_min':min(cosines),'cross_normal_cosine_max':max(cosines),
        'front_triangle_ids':front,'back_triangle_ids':back,
        'major_vertical_walls':[{'block':key[0],'axis':'XYZ'[key[1]],'coordinate':key[2],**plane} for key,plane in walls]}


def check_oracle(asset, oracle):
    fields = json.loads((oracle/'nif-fieldmap.json').read_text(encoding='utf-8'))
    qualified = json.loads((oracle/'main-qualification-01.json').read_text(encoding='utf-8'))
    expected = {x['path']: x for x in qualified['raw_payload_checks']}
    assert len(asset['required_files']) == len(expected)
    for f in asset['required_files']:
        assert f['sha256'] == expected[f['logical_path']]['sha256'] and f['size'] == expected[f['logical_path']]['size']
    raw = Path(asset['nif']['physical_path']).read_bytes()
    assert len(asset['surfaces']) == len(fields['shapes'])
    for s, shape in zip(asset['surfaces'], fields['shapes']):
        desc = shape['descriptor']
        assert s['metadata']['vertex_data_source_offset'] == shape['vertex_data_offset']
        assert s['metadata']['index_data_source_offset'] == shape['index_data_offset']
        assert s['metadata']['descriptor']['raw_hex'] == desc['raw_hex']
        for i, (p, uv) in enumerate(zip(s['positions'], s['uvs'])):
            offset = shape['vertex_data_offset']+i*desc['stride']
            assert p == list(struct.unpack_from('<3e', raw, offset))
            assert uv == list(struct.unpack_from('<2e', raw, offset+desc['offsets']['uv']))
        assert s['indices'] == list(struct.unpack_from('<'+'H'*(shape['triangles']*3), raw, shape['index_data_offset']))
        material = s['material']
        mf = json.loads((oracle/'material-fieldmaps'/(Path(material['source']['logical_path']).stem+'.json')).read_text(encoding='utf-8'))
        native = {f['name']: f for f in material['metadata']['fields']}
        assert len(native) == len(mf['fields'])
        for f in mf['fields']:
            g = native[f['name']]
            assert g['source_offset'] == f['offset'] and g['width'] == f['width'] and g['value'] == f['value']
            for k in ('raw_bits', 'payload_hex'):
                if k in f: assert g[k] == f[k]
        assert material['root_template'] and asset['unconsumed_features']
    return fields


def checker_dds(size=64):
    # Generated development-only legacy RGBA8. No original texture bytes.
    header = bytearray(128); header[:4] = b'DDS '
    for at, value in {4:124, 8:0x100f, 12:size, 16:size, 20:size*4, 28:1,
                      76:32, 80:0x41, 88:32, 92:255, 96:65280, 100:16711680,
                      104:4278190080, 108:0x1000}.items(): struct.pack_into('<I', header, at, value)
    colors = ((255,32,32,255), (32,255,32,255), (32,32,255,255), (192,192,192,255))
    pixels = bytes(c for y in range(size) for x in range(size) for c in colors[(2 if y>=size//2 else 0)+(1 if x>=size//2 else 0)])
    return bytes(header)+pixels


def verify_checker(samples):
    colors = ((255,32,32), (32,255,32), (32,32,255), (192,192,192))
    checked = 0
    for uv, surface, rgb in samples.values():
        m = surface['material']; v = [uv[i]*m['uv_scale'][i]+m['uv_offset'][i] for i in range(2)]
        v = [z%1 if m['wrap_u' if i==0 else 'wrap_v'] else min(max(z,0),1-1e-9) for i,z in enumerate(v)]
        # Two actual texels of seam margin, not a fixed UV fraction that would
        # discard a real trim surface's narrow V interval entirely.
        if any(min(abs(z-t) for t in (0,.5,1)) < 2/surface['diffuse'][key]
               for z,key in zip(v,('width','height'))): continue
        expected = colors[(2 if v[1]>=.5 else 0)+(1 if v[0]>=.5 else 0)]
        assert max(abs(a-b) for a,b in zip(expected, rgb)) <= 2, (v, rgb, expected)
        checked += 1
    assert checked > 30
    return checked


def acceptance(runner, fixture, logical, oracle):
    work = runner.work; initial = source_hashes(fixture); report = {}; checkpoints = []
    save(work/'original-input-hashes.json',initial)
    def frozen(label):
        observed = source_hashes(fixture)
        checkpoints.append({'label':label,'hashes':observed,'equal':observed==initial})
        save(work/'original-hash-checkpoints.json',checkpoints)
        assert observed == initial, 'original source bytes changed'
    def args(root=fixture): return ['--game','fallout4','--root',root,'--input',logical]
    def render(label, root=fixture, extra=(), error=None):
        frozen('before-'+label); destination = work/label
        stages_before = set(work.glob('.bgs-scene-stage-*'))
        result = runner.call(label, ['render-asset', *args(root), '--out', destination, *extra], error)
        frozen('after-'+label)
        assert set(work.glob('.bgs-scene-stage-*')) == stages_before, 'operation left owned staging residue'
        if error:
            assert not destination.exists()
            return result
        assert destination.is_dir()
        return frame_readback(destination)
    # The first positive asset operation is the native CLI render, not a predecoder.
    baseline = render('original')
    meta, raw, width, height = baseline
    fields = check_oracle(meta['asset'], oracle)
    report['source_front_proof'] = source_front_proof(meta,fields)
    baseline_samples, report['original_projection'] = coverage_samples(*baseline)
    proof = report['source_front_proof']; projection = report['original_projection']
    assert projection['retained_source_front_triangles']==proof['front_triangle_ids']
    assert projection['rejected_source_back_triangles']==proof['back_triangle_ids']
    for wall in proof['major_vertical_walls']:
        assert all(projection['visible_triangle_sample_counts'].get(label,0)>0 for label in wall['triangles']), 'major authored-front wall was not visibly sampled'
    report['original'] = {'png_raw_equal': True, 'vertices': meta['asset']['vertex_count'],
                          'triangles': meta['asset']['triangle_count'], 'raw_oracle_equal': True}
    inspect = runner.call('inspect', ['inspect', *args()])
    assert not inspect['graphics_device_created'] and not inspect['native_process']['graphics_device_created']
    assert not any(Path(m['path']).name.lower() == 'd3d10warp.dll' for m in inspect['native_process']['modules'])
    assert inspect['asset'] == meta['asset']
    capability_assertions(runner.call('caps', ['caps','--json']))
    camera = meta['render']['camera']; locks = ['--target-x',camera['target'][0],'--target-y',camera['target'][1],
        '--target-z',camera['target'][2],'--span',camera['vertical_span']]
    def copy(label):
        dest = work/(label+'-inputs'); shutil.copytree(fixture, dest)
        assert source_hashes(dest) == initial
        return dest
    checker = copy('checker')
    for surface in meta['asset']['surfaces']:
        (checker/surface['diffuse']['source']['logical_path']).write_bytes(checker_dds())
    check = render('checker', checker, locks)
    checker_samples, report['checker_projection'] = coverage_samples(*check)
    assert check[0]['render']['camera']['view_clip_matrix'] == meta['render']['camera']['view_clip_matrix']
    def geometry_hashes(frame):
        return [(s['block_index'],s['vertices']['sha256'],s['indices']['sha256']) for s in frame[0]['native_sidecars']]
    assert geometry_hashes(check) == geometry_hashes(baseline)
    assert set(checker_samples) == set(baseline_samples)
    report['checker_samples'] = verify_checker(checker_samples)
    uvroot = copy('uv')
    for surface in meta['asset']['surfaces']:
        (uvroot/surface['diffuse']['source']['logical_path']).write_bytes(checker_dds())
        p = uvroot/surface['material']['source']['logical_path']; data = bytearray(p.read_bytes())
        for f in surface['material']['metadata']['fields']:
            # Exact native field identities, no search/replace of source bytes.
            if f['name'] in ('fUOffset','fVOffset','fUScale','fVScale'):
                struct.pack_into('<f',data,f['source_offset'], {'fUOffset':.25,'fVOffset':.125,'fUScale':.5,'fVScale':1.5}[f['name']])
        p.write_bytes(data)
    uvframe = render('uv', uvroot, locks)
    uv_samples, report['uv_projection'] = coverage_samples(*uvframe)
    assert geometry_hashes(uvframe) == geometry_hashes(baseline)
    assert set(uv_samples) == set(checker_samples)
    report['uv_samples'] = verify_checker(uv_samples)
    assert report['uv_samples'] > 30
    report['uv_changed_samples'] = sum(v[2] != checker_samples[k][2] for k,v in uv_samples.items())
    assert report['uv_changed_samples'] > 30, 'UV intervention did not change expected samples'
    # Transform a source NiNode, not the decoded output. Retain camera target/span.
    transformed = copy('transform'); p = transformed/logical; data = bytearray(p.read_bytes())
    node = fields['nodes'][0]
    span = camera['vertical_span']; angle = math.radians(12)
    rotation = [math.cos(angle),-math.sin(angle),0,math.sin(angle),math.cos(angle),0,0,0,1]
    # Derive offsets by fieldmap names; no fixed byte offsets in product code.
    at = node['transform']['offset']
    struct.pack_into('<3f9ff',data,at,span*.09,0,span*.04,*rotation,.8)
    p.write_bytes(data)
    changed = render('transform', transformed, locks)
    _, report['transform_projection'] = coverage_samples(*changed)
    assert changed[0]['asset']['surfaces'][0]['world_matrix'] != meta['asset']['surfaces'][0]['world_matrix'], 'node intervention did not apply'
    for old, new in zip(meta['asset']['surfaces'],changed[0]['asset']['surfaces']):
        assert old['positions'] == new['positions'] and old['uvs'] == new['uvs'] and old['indices'] == new['indices']
        for point in old['positions']:
            original = matvec(old['world_matrix'],point)[:3]; observed = matvec(new['world_matrix'],point)[:3]
            expected = [sum(rotation[3*r+c]*original[c]*.8 for c in range(3)) + (span*.09 if r==0 else span*.04 if r==2 else 0) for r in range(3)]
            assert max(abs(a-b) for a,b in zip(observed,expected)) < .003
    assert report['transform_projection']['projected_bounds'] != report['original_projection']['projected_bounds']
    angled = render('camera', extra=[*locks,'--yaw-deg',70,'--pitch-deg',15])
    _, report['camera_projection'] = coverage_samples(*angled)
    assert angled[0]['render']['camera']['view_clip_matrix'] != camera['view_clip_matrix']
    assert angled[1] != raw
    negatives = [([], 'invalid_arguments'), (['bogus'], 'invalid_arguments'),
        (['inspect','--root',fixture,'--input',logical], 'invalid_arguments'),
        (['inspect',*args(),'--game','fallout4'], 'invalid_arguments'),
        (['inspect','--game','starfield','--root',fixture,'--input',logical], 'unsupported_game'),
        (['inspect',*args(),'--unknown'], 'invalid_arguments'),
        (['inspect','--game','fallout4','--root',fixture,'--input','../escape.nif'], 'unsafe_path'),
        (['inspect','--game','fallout4','--root',fixture,'--input','meshes/wrong.txt'], 'unsupported_format')]
    for i,(argv,error) in enumerate(negatives): runner.call('usage-'+str(i),argv,error)
    for name,value in [('nan','nan'),('infinity','inf'),('overflow','1e99'),('junk','12x')]:
        render('float-'+name,extra=['--yaw-deg',value],error='invalid_arguments')
    render('target-incomplete',extra=['--target-x',1],error='invalid_arguments')
    render('bad-size',extra=['--width',0],error='invalid_arguments')
    render('bad-device',extra=['--device','hardware'],error='unsupported_feature')
    cleaned = render('camera-overflow',extra=['--span','1e-40'],error='invalid_arguments')
    assert cleaned['error']['context']['owned_staging_cleanup'] == 'complete'
    for i,f in enumerate(meta['asset']['required_files']):
        missing = copy('missing-'+str(i)); (missing/f['logical_path']).unlink()
        render('missing-'+str(i),missing,error='missing_asset')
    for label, logical_file, edit, expected in [
        ('truncate',logical,lambda d:d[:80], 'malformed_input'),
        ('bad-index',logical,lambda d: d[:fields['shapes'][0]['index_data_offset']]+b'\xff\xff'+d[fields['shapes'][0]['index_data_offset']+2:], 'malformed_input'),
        ('nif-version',logical,lambda d:d[:fields['version']['offset']]+struct.pack('<I',0)+d[fields['version']['offset']+4:], 'unsupported_format'),
        ('bgsm-version',meta['asset']['surfaces'][0]['material']['source']['logical_path'],lambda d:d[:4]+struct.pack('<I',99)+d[8:], 'unsupported_format'),
        ('dds-format',meta['asset']['surfaces'][0]['diffuse']['source']['logical_path'],lambda d:d[:84]+b'FAIL'+d[88:], 'unsupported_format')]:
        root = copy(label); p = root/logical_file; p.write_bytes(edit(p.read_bytes()))
        render(label,root,error=expected)
    sentinel = work/'existing'; sentinel.mkdir(); (sentinel/'sentinel').write_bytes(b'unchanged')
    for label,destination,error in [('exists',sentinel,'output_exists'),('root-overlap',fixture,'unsafe_path'),
        ('inside-root',fixture/'new-result','unsafe_path'),('ancestor-root',fixture.parent,'unsafe_path'),
        ('input-overlap',fixture/logical,'unsafe_path')]:
        runner.call(label,['render-asset',*args(),'--out',destination],error)
        frozen('after-'+label); assert (sentinel/'sentinel').read_bytes()==b'unchanged'
    # Only the executable is relocated. No scripts, DLLs or predecoded input beside it.
    relocation = work/'relocated-原生-é'; relocation.mkdir()
    relocated_exe = relocation/'bgs-scene.exe'; shutil.copyfile(runner.exe,relocated_exe)
    clean = {k:v for k,v in runner.env.items() if k.upper() not in ('PYTHONHOME','PYTHONPATH','VIRTUAL_ENV','CONDA_PREFIX')}
    clean['PATH'] = str(Path(os.environ['SystemRoot'])/'System32')
    destination = work/'relocated-frame'
    runner.call('relocation',['render-asset',*args(),'--out',destination],exe=relocated_exe,env=clean)
    relocated_frame = frame_readback(destination)
    assert relocated_frame[0]['native_process']['image'] == str(relocated_exe)
    assert relocated_frame[0]['native_process']['image_sha256'] == digest(runner.exe)
    coverage_samples(*relocated_frame)
    assert sorted(p.name for p in relocation.iterdir()) == ['bgs-scene.exe']
    frozen('after-relocation')
    report['relocation'] = {'exe_only':True,'clean_path':clean['PATH'],
                            'process_evidence':'commands.json; native image plus at most one invisible system conhost, no unaccounted descendants'}
    report['original_hashes_unchanged'] = True
    return report


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--exe',type=Path,required=True); p.add_argument('--work-root',type=Path,required=True)
    p.add_argument('--fixture',type=Path); p.add_argument('--input'); p.add_argument('--oracle-root',type=Path)
    p.add_argument('--red-capabilities',action='store_true')
    a = p.parse_args()
    if os.name != 'nt': raise RuntimeError('Windows required before filesystem side effects')
    root = a.work_root.resolve(strict=True)
    if root == Path(root.anchor) or not root.is_dir(): raise ValueError('existing owned work root required')
    fixture = a.fixture.resolve(strict=True) if a.fixture else None
    if fixture and (root == fixture or root.is_relative_to(fixture) or fixture.is_relative_to(root)):
        raise ValueError('test work root overlaps input root')
    work = root/('acceptance-'+uuid.uuid4().hex); work.mkdir()
    before = sorted(x.name for x in Path(root.anchor).iterdir()); save(work/'drive-root-before.json',before)
    result = {'ok':False,'work':str(work)}
    runner = Runner(work,a.exe.resolve(strict=True))
    try:
        if a.red_capabilities:
            capability_assertions(runner.call('red-caps',['caps']))
            raise AssertionError('counterfactual unexpectedly passed')
        assert fixture and a.input and a.oracle_root, 'fixture/input/oracle-root required'
        result['checks'] = acceptance(runner,fixture,a.input,a.oracle_root.resolve(strict=True))
        result['ok'] = True
    except Exception as error:
        result['error'] = str(error)
        import traceback
        result['traceback'] = traceback.format_exc()
    finally:
        after = sorted(x.name for x in Path(root.anchor).iterdir()); save(work/'drive-root-after.json',after)
        result['drive_root_unchanged'] = before == after
        if before != after: result['ok'] = False
        save(work/'verification.json',result)
        print(json.dumps(result,ensure_ascii=False))
    return 0 if result['ok'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
