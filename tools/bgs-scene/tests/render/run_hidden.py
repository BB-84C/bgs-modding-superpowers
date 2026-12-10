"""Development-only hidden, bounded build/test. All output lives in --work.

Launch this script with pythonw (or a hidden Popen), file stdio and --work NEW_DIR.
It records state.json and child exit evidence; the controller need not wait/poll.
Pillow is an independent development decoder, never a product dependency.
"""
import argparse
import ctypes
from ctypes import wintypes
import json
import math
import os
from pathlib import Path
import subprocess
import sys


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--counterfactual', action='store_true')
    args = parser.parse_args()
    if sys.platform != 'win32':
        raise RuntimeError('Windows only; checked before any filesystem side effect')
    source = Path(__file__).resolve().parent
    repo = source.parents[3]
    assert (repo / 'AGENTS.md').is_file() and (repo / 'tools/bgs-scene/cmake/BgsSceneCore.cmake').is_file()
    allowed = repo / '.opencode/artifacts/bgs-scene-phase2b-fo4/render'
    assert allowed.resolve().is_relative_to(repo), 'artifact root must remain in repository'
    work = args.work.resolve()
    assert work != allowed and work.is_relative_to(allowed.resolve()), 'work must be a NEW renderer artifact child'
    work.mkdir(parents=True, exist_ok=False)
    temp = work / 'tmp'; temp.mkdir()
    os.environ.update(TEMP=str(temp), TMP=str(temp), PYTHONUTF8='1', PYTHONDONTWRITEBYTECODE='1')
    state = {'pid': os.getpid(), 'scope': 'synthetic mechanism only', 'children': [], 'phase': 'starting'}

    def save():
        (work / 'state.json').write_text(json.dumps(state, indent=2), encoding='utf-8')

    # A private Job Object with kill-on-close bounds the entire build/test tree.
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.CreateJobObjectW.argtypes = [ctypes.c_void_p, wintypes.LPCWSTR]
    kernel.CreateJobObjectW.restype = wintypes.HANDLE
    kernel.SetInformationJobObject.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD]
    kernel.AssignProcessToJobObject.argtypes = [wintypes.HANDLE, wintypes.HANDLE]
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    class Basic(ctypes.Structure):
        _fields_ = [('process_time', ctypes.c_int64), ('job_time', ctypes.c_int64), ('flags', wintypes.DWORD),
                    ('min_ws', ctypes.c_size_t), ('max_ws', ctypes.c_size_t), ('active', wintypes.DWORD),
                    ('affinity', ctypes.c_size_t), ('priority', wintypes.DWORD), ('scheduling', wintypes.DWORD)]
    class Io(ctypes.Structure):
        _fields_ = [(n, ctypes.c_uint64) for n in ('r','w','o','rb','wb','ob')]
    class Extended(ctypes.Structure):
        _fields_ = [('basic', Basic), ('io', Io), ('process_mem', ctypes.c_size_t), ('job_mem', ctypes.c_size_t),
                    ('peak_process', ctypes.c_size_t), ('peak_job', ctypes.c_size_t)]
    def run(command, name, timeout):
        state['phase'] = name; save()
        job = kernel.CreateJobObjectW(None, None)
        if not job: raise ctypes.WinError(ctypes.get_last_error())
        info = Extended(); info.basic.flags = 0x2000
        proc = None
        record = None
        try:
            if not kernel.SetInformationJobObject(job, 9, ctypes.byref(info), ctypes.sizeof(info)):
                raise ctypes.WinError(ctypes.get_last_error())
            with (work / (name + '.log')).open('wb') as log:
                proc = subprocess.Popen(command, cwd=repo, env=os.environ, stdin=subprocess.DEVNULL,
                                        stdout=log, stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW)
                if not kernel.AssignProcessToJobObject(job, wintypes.HANDLE(proc._handle)):
                    proc.kill(); proc.wait(timeout=10)
                    raise ctypes.WinError(ctypes.get_last_error())
                record = {'pid': proc.pid, 'command': list(map(str, command))}; state['children'].append(record); save()
                record['exit_code'] = proc.wait(timeout=timeout); save()
                if record['exit_code']: raise RuntimeError(name + ' failed; see log')
        finally:
            kernel.CloseHandle(job)  # Includes any own compiler descendants on timeout.
            if proc is not None and proc.poll() is None: proc.wait(timeout=10)
            if record is not None:
                record['exit_code'] = proc.returncode
                record['job_closed_descendants_reaped'] = True
                save()
    try:
        build = work / 'build'
        run(['cmake','-S',str(source),'-B',str(build),'-G','Visual Studio 17 2022','-A','x64',
             '-DBGS_RENDER_COUNTERFACTUAL=' + ('ON' if args.counterfactual else 'OFF')], 'configure', 120)
        run(['cmake','--build',str(build),'--config','Release','--','/nodeReuse:false','/maxcpucount:2'], 'build', 240)
        run([str(build/'Release/render_tests.exe'),str(work/'frames')], 'native', 120)
        if args.counterfactual: raise AssertionError('empty-frame counterfactual unexpectedly passed')
        verify(work / 'frames', work)
        state['phase']='done'; state['ok']=True
    except Exception as error:
        state.update(phase='failed', ok=False, error=str(error))
    finally:
        save()
    return 0 if state.get('ok') else 1


def verify(frames, work):
    from PIL import Image
    report = {}
    for path in sorted(frames.glob('*.png')):
        name = path.stem
        meta = json.loads(path.with_suffix('.json').read_text(encoding='utf-8'))
        with Image.open(path) as image:
            decoded = image.convert('RGBA').tobytes()
            width, height = image.size
        raw = path.with_suffix('.rgba').read_bytes()
        assert raw == decoded, name + ' PNG differs from raw'
        assert all(raw[i] == 255 for i in range(3, len(raw), 4))
        assert meta['audit']['own_top_level_windows']['count'] == 0
        assert meta['device']['driver_type'] == 'D3D_DRIVER_TYPE_WARP'
        assert meta['device']['software_adapter'] is True
        assert meta['audit']['warp_module_loaded'] is True
        assert meta['audit']['no_window_creation_apis_used'] is True
        assert meta['mode']=='base-color-local-v1'
        assert all(d['sampling_policy']=='diffuse_role_srgb' and not d['dds_header_srgb_tag_observed']
                   and not d['alpha_blend'] and not d['alpha_test'] and d['source_alpha']==1 for d in meta['draws'])
        # No target application's DLLs; system GPU-vendor OS components are not app DLLs.
        assert meta['audit']['forbidden_application_modules'] == []
        nonblack = [(i//4 % width, i//4//width) for i in range(0,len(raw),4) if any(raw[i:i+3])]
        bbox = [min(x for x,y in nonblack), min(y for x,y in nonblack), max(x for x,y in nonblack), max(y for x,y in nonblack)] if nonblack else None
        entry = {'size':[width,height], 'nonblack_pixels':len(nonblack), 'bbox':bbox, 'png_raw_equal':True}
        if name in ('checker','wrap','clamp-u','clamp-v','scale','transform','bc1','bc3','bc3-mip'):
            # Independent camera oracle for yaw=pitch=0, target=0, span=3:
            # world X maps right; world Z maps up; pixel centers, no half-pixel fudge.
            xs = (-1,1) if name != 'transform' else (-0.1,0.9)
            expected = [math.ceil(width/2+xs[0]*height/3-0.5), math.ceil(height/2-height/3-0.5),
                        math.ceil(width/2+xs[1]*height/3-0.5)-1, math.ceil(height/2+height/3-0.5)-1]
            assert bbox == expected, (name, bbox, expected)
            entry['independent_projected_bbox']=expected
        if name in ('checker','wrap','clamp-u','clamp-v','scale'):
            colors = [(255,0,0),(0,255,0),(0,0,255),(128,128,128)]
            scale = (2,0.5) if name == 'scale' else (1,1)
            offset = (-0.25,0.25) if name == 'scale' else ((0.75,-0.75) if name != 'checker' else (0,0))
            count=0
            for y in range(45,196,10):
                for x in range(85,236,10):
                    u=((x+0.5-width/2)/(height/3)+1)/2
                    v=(1-(height/2-y-0.5)/(height/3))/2
                    u=u*scale[0]+offset[0]; v=v*scale[1]+offset[1]
                    u=min(max(u,0),1-1e-8) if name=='clamp-u' else u%1
                    v=min(max(v,0),1-1e-8) if name=='clamp-v' else v%1
                    # Linear sampler: only sample interiors, not transitions/seams.
                    if min(abs(u-z) for z in (0,0.5,1))<0.09 or min(abs(v-z) for z in (0,0.5,1))<0.09: continue
                    expected=colors[(2 if v>=0.5 else 0)+(1 if u>=0.5 else 0)]
                    pixel=raw[(y*width+x)*4:(y*width+x)*4+3]
                    assert all(abs(c-e)<=1 for c,e in zip(pixel,expected)), (name,x,y,list(pixel),expected)
                    count+=1
            assert count>20
            entry['independent_uv_samples']=count
        if name in ('bc1','bc3','bc3-mip'):
            center=list(raw[(height//2*width+width//2)*4:][:4])
            assert center == ([0,255,0,255] if name=='bc3-mip' else [255,0,0,255]), (name,center)
            entry['center_rgba']=center
        if name in ('depth','no-ztest','no-zwrite','equal-depth'):
            center=list(raw[(height//2*width+width//2)*4:][:4])
            assert center == ([255,0,0,255] if name=='depth' else [0,255,0,255]), (name,center)
            entry['center_rgba']=center
        if name=='angled':
            yaw=math.radians(35); pitch=math.radians(25)
            right=(math.cos(yaw),math.sin(yaw),0)
            up=(-math.sin(yaw)*math.sin(pitch),math.cos(yaw)*math.sin(pitch),math.cos(pitch))
            points=[(-1,0,1),(1,0,1),(1,0,-1),(-1,0,-1)]
            projected=[(width/2+sum(a*b for a,b in zip(right,p))*height/3,
                        height/2-sum(a*b for a,b in zip(up,p))*height/3) for p in points]
            count=0
            for y in range(0,height,4):
                for x in range(0,width,4):
                    edges=[]
                    for (ax,ay),(bx,by) in zip(projected,projected[1:]+projected[:1]):
                        edges.append(((bx-ax)*(y+0.5-ay)-(by-ay)*(x+0.5-ax))/math.hypot(bx-ax,by-ay))
                    if min(abs(e) for e in edges)<2: continue
                    inside=all(e>0 for e in edges) or all(e<0 for e in edges)
                    pixel=raw[(y*width+x)*4:(y*width+x)*4+3]
                    assert bool(any(pixel))==inside, ('angled coverage',x,y)
                    count+=1
            assert count>4000
            entry['independent_rotated_mask_samples']=count
        if name=='away': assert len(nonblack)==0
        if name=='default': assert bbox and 0<bbox[0]<bbox[2]<width-1 and 0<bbox[1]<bbox[3]<height-1
        report[name]=entry
    assert len(report)==16
    (work/'verification.json').write_text(json.dumps(report,indent=2),encoding='utf-8')


if __name__ == '__main__':
    raise SystemExit(main())
