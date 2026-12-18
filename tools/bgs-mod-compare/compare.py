"""Compare one enabled MO2 mod, with the same camera on both sides."""
import argparse
import asyncio
from contextlib import asynccontextmanager
from datetime import timedelta
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time
import uuid

from mcp import ClientSession, StdioServerParameters
from mcp.client.stdio import stdio_client
from PIL import Image

from comparison import compare, read_frame, references, file_slots, owner_slot
from managed import experiment, guard, temporary_profile, _closed, _ordinary
from conflicts import visible, preview

TOOLS = Path(__file__).resolve().parents[1]
LAUNCHER = TOOLS / 'mo2-vfs-launcher'


def save(path, obj):
    path.write_text(json.dumps(obj, indent=2, ensure_ascii=False), encoding='utf-8')


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def runtime(folder):
    # The host supplies the trusted executable, organizer launch service and
    # permissions. Never set a permission ceiling, target or config in response
    # to an input argument. Keep the per-run servers' registries private.
    names = {'PATH', 'PATHEXT', 'SYSTEMROOT', 'WINDIR', 'COMSPEC', 'PROGRAMDATA',
             'PROGRAMFILES', 'PROGRAMFILES(X86)', 'USERPROFILE', 'APPDATA', 'LOCALAPPDATA',
             'HOMEDRIVE', 'HOMEPATH', 'PSMODULEPATH', 'USERNAME'}
    env = {k:v for k,v in os.environ.items() if k.upper() in names or k.startswith('BGS_')}
    for key in ('BGS_MO2_ROOT', 'BGS_MO2_PROFILE', 'BGS_SCENE_DRAW_MAP'):
        env.pop(key, None)
    tmp = folder/'tmp'
    tmp.mkdir()
    sessions = folder/'registry'
    sessions.mkdir()
    env.update(TEMP=str(tmp), TMP=str(tmp), TMPDIR=str(tmp), PYTHONUTF8='1',
               PYTHONDONTWRITEBYTECODE='1', BGS_XEDIT_SESSION_REGISTRY=str(sessions),
               BGS_XEDIT_CLIENT_SCRIPT=str(LAUNCHER/'xedit-client.ps1'),
               BGS_MO2_SIDECAR_PYTHON_EXE=sys.executable,
               BGS_SCENE_PYTHON=sys.executable, BGS_SCENE_MSAA='0',
               BGS_SCENE_PRODUCT_ROOT=str(TOOLS/'bgs-scene'),
               BGS_SCENE_SCRIPT=str(TOOLS/'bgs-scene'/'scripts'/'bgs_scene_worker.py'),
               BGS_SCENE_ASSETS_ENGINE_SRC=str(TOOLS/'mo2-assets-engine'/'src'),
               BGS_MO2_ASSETS_ENGINE=str(TOOLS/'mo2-assets-engine'/'src'),
               PYTHONPATH=os.pathsep.join(str(TOOLS/p/'src') for p in ('mo2-mcp-sidecar','mo2-assets-engine')))
    return env


@asynccontextmanager
async def server(kind, env):
    script = TOOLS/kind/'dist'/'index.js'
    if not script.is_file():
        raise FileNotFoundError(f'Build the co-located {kind} first: {script}')
    params = StdioServerParameters(command='node',args=[str(script)],env=env,cwd=script.parent)
    async with stdio_client(params) as (reader, writer):
        async with ClientSession(reader, writer) as client:
            await client.initialize()

            async def call(tool, /, **args):
                result = await client.call_tool(tool, args, read_timeout_seconds=timedelta(seconds=7500))
                text = next((p.text for p in result.content if p.type == 'text'), '')
                body = json.loads(text)
                if result.isError or body.get('ok') is not True:
                    raise RuntimeError(f'{tool}: {str(body)[:1200]}')
                for field in ('result','data','snapshot'):
                    if field in body:
                        return body[field]
                return body
            yield call


def close_organizer(folder, env):
    """Only undo the supervisor lease from *this* launch. Abort pins the PID
    and birth, waits for normal exit, restores the profile and hands back the slot."""
    state = Path(env['BGS_MO2_PROFILE_STATE_DIR'])
    pending = []
    for entry in state.iterdir():
        if not re.fullmatch('[0-9a-f]{32}',entry.name):
            continue
        req = json.loads((entry/'request.json').read_text(encoding='utf-8-sig'))
        if (req['profile'] != folder.name or Path(req['root']) != folder.parent.parent or
                req['action'] != 'Ensure' or req['restore'] != 'yes'):
            raise RuntimeError('Unrecognized profile lease; refusing to close it')
        if (entry/'done.json').is_file():
            if not json.loads((entry/'done.json').read_text(encoding='utf-8-sig')).get('ok'):
                raise RuntimeError(f'Check supervisor result: {entry}')
            continue
        pending.append(entry)
    if len(pending) != 1:
        raise RuntimeError(f'Expected one own MO2 lease, got {len(pending)}; see {state}')
    entry = pending[0]
    ready = json.loads((entry/'ready.json').read_text(encoding='utf-8-sig'))
    if ready.get('reused') or ready.get('leaseToken') != entry.name:
        raise RuntimeError('Cannot close an existing or unverified organizer')
    result = subprocess.run(['pwsh','-NoProfile','-NonInteractive','-File',
                             str(LAUNCHER/'mo2-profile-launch.ps1'),'-Action','Abort','-Token',entry.name],
                            env=env, capture_output=True, text=True, encoding='utf-8', timeout=45,
                            creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0),check=True)
    data = json.loads(result.stdout)
    if (not data.get('ok') or data.get('leaseToken') != entry.name or
            data.get('restoration') not in ('unchanged','restored') or not data.get('slotReleased')):
        raise RuntimeError(f'Organizer cleanup unconfirmed: {data}')


@asynccontextmanager
async def live(folder, env, game, data, *, close_mo=True):
    # Unique per-side lease journal: the second launch cannot adopt the first.
    async with server('xedit-mcp',env) as xedit:
        started = await xedit('xedit_start', launchMode='mo2', gameMode=game,
                              moRoot=str(folder.parent.parent), moProfile=folder.name,
                              launcherPath=env['BGS_XEDIT_STOCK_EXECUTABLE'], dataPath=str(data))
        sid = started['sessionId']
        try:
            deadline = time.monotonic()+1000
            while True:
                state = await xedit('xedit_status',session=sid)
                if state['status']=='ready':
                    break
                if state['status']!='starting' or time.monotonic()>deadline:
                    raise RuntimeError(f'xEdit launch failed for {folder.name}: {state}')
                await asyncio.sleep(1)
            current = await xedit('xedit_session', session=sid)
            if current.get('consentEnabled') is not False or current.get('dirty'):
                raise RuntimeError('Expected a clean read-only xEdit session')
            async def native(command, **kwargs):
                return await xedit('xedit_call',session=sid,command=command,args=kwargs)
            async def inspect(**kwargs):
                return await xedit('xedit_inspect_conflicts',session=sid,**kwargs)
            native.inspect = inspect
            yield sid, native
        finally:
            state = await xedit('xedit_status', session=sid)
            if state['status']=='ready':
                dirty = await xedit('xedit_dirty',session=sid)
                if dirty.get('dirty') is not False or dirty.get('pendingShutdownSave',{}).get('count') != 0:
                    raise RuntimeError(f'Unexpected unsaved changes: left {sid} open')
            await xedit('xedit_stop',session=sid)
            if close_mo:
                close_organizer(folder,env)


async def roster(native, files, selector, window):
    slots = file_slots(files)
    form = selector.get('cell') or selector['worldspace']
    owner = slots[owner_slot(form, slots)]
    grids = [None]
    if 'worldspace' in selector:
        (x0,y0),(x1,y1) = (window or {}).get('applied') or (selector['grid'][:2], selector['grid'][2:])
        grids = [[x,y] for x in range(x0,x1+1) for y in range(y0,y1+1)]
    rows = []
    for grid in grids:
        args = dict(file=owner,formId=form,offset=0,limit=500,maxRefs=100000)
        if grid is not None:
            args['grid'] = grid
        while True:
            page = await native('cell.references', **args)
            if page.get('collectionTruncated'):
                raise ValueError('Incomplete cell roster; no partial attribution')
            rows.extend(page['references'])
            if not page.get('hasMore'):
                break
            args['offset'] += len(page['references'])
            if not page['references'] or args['offset']>=100000:
                raise ValueError('Invalid cell roster pagination')
    return references(files,rows), owner


def validate_view(request, view, expected_source):
    actual_source = view.get('asset_source') if 'grid' in request else (view.get('cell') or {}).get('asset_source')
    if actual_source != expected_source:
        raise RuntimeError(f'Unexpected asset source: {actual_source!r}')
    def close(a, b):
        if isinstance(a, list):
            return isinstance(b,list) and len(a)==len(b) and all(close(x,y) for x,y in zip(a,b))
        return type(a) in (int,float) and type(b) in (int,float) and math.isclose(a,b,rel_tol=1e-7,abs_tol=1e-5)
    for key, value in camera_key(request['camera']).items():
        if not close(value, view['camera'].get(key)):
            raise RuntimeError(f'Scene did not use requested camera {key}; check height and projection')


def exterior_skips(scene_root, view):
    """Read only the skip ledger bound to this finite view, never another run."""
    sid = view.get('session_id','')
    if not re.fullmatch(r'sv_[a-f0-9]{16}',sid):
        raise ValueError('Unexpected exterior session id')
    build = scene_root/sid/sid/'build'
    ledger = build/'skipped.json'
    if Path(view['root']) != build/'root' or ledger.resolve(strict=True)!=ledger:
        raise ValueError('Exterior ledger does not belong to this run')
    rows = json.loads(ledger.read_text(encoding='utf8'))
    if (rows.get('schema')!='bgs-scene-exterior-skips/v1' or not isinstance(rows.get('entries'),list)
            or len(rows['entries']) != rows['count'] or rows['count'] != view['package']['skipped']):
        raise ValueError('Exterior ledger does not match the capture receipt')
    return rows['entries']


async def capture(mo, env, root, folder, mod, side, request, *, audit=None):
    side.mkdir()
    for key, leaf in (('BGS_MO2_PROFILE_STATE_DIR','leases'),('BGS_SCENE_WORK_ROOT','scene'),
                      ('BGS_MO2_ASSETS_CACHE','index'),('BGS_SCENE_VIEW_CACHE','view-cache'),
                      ('BGS_SCENE_DRAW_MAP','draw-map')):
        path=side/leaf
        path.mkdir()
        env[key]=str(path)
    client_tmp = Path(env['TEMP']) / ('xedit-' + side.name)
    client_tmp.mkdir()
    env['XEDIT_CLIENT_SESSION_BASE_PATH'] = str(client_tmp)
    status = await mo('mo2_status', profile=folder.name)
    game = {'skyrimse':'SkyrimSE','fallout4':'Fallout4'}[status['game'].lower()]
    launch = {} if audit is None else {'close_mo':False}
    async with live(folder,env,game,Path(status['game_path'])/'Data',**launch) as (sid,native):
        files = (await native('files.list'))['files']
        print(f'{side.name}: {len(files)} files, rendering {sid}', file=sys.stderr,flush=True)
        retain_ledger = audit is not None and 'grid' in request
        scene_root = side/'scene'
        scene_id = _ordinary(scene_root)
        async with server('bgs-scene-mcp',env) as scene:
            extra = {'keepPackage':True} if retain_ledger else {}
            view = await scene('scene_view',session=sid,out=str(side),**request,**extra)
        if retain_ledger:
            # Finite scene_view has already closed Godot. Drop the package
            # before any further readback; retain only the small skip ledger.
            try:
                view['exterior_skips'] = exterior_skips(scene_root, view)
            finally:
                if _ordinary(scene_root) != scene_id or scene_root.resolve()!=scene_root:
                    raise RuntimeError('Unverified scene directory; refusing cleanup')
                guard(scene_root)
                shutil.rmtree(scene_root)
        if (view.get('zeroConfig',{}).get('launchMode') != 'mo2' or
                view['zeroConfig']['session'] != sid or not view.get('camera')):
            raise RuntimeError('Scene did not report the requested MO2 session and camera')
        validate_view(request, view, f'mo2:{root}:{folder.name}')
        refs,owner = await roster(native,files,request,view.get('near_window'))
        if audit is not None:
            await audit(native.inspect, refs, view)
    evidence = side/'draw-map'
    png = Path(view['png']['path']).resolve(strict=True)
    reported_hash = view['png'].get('sha256')
    if (png.parent != side or png.stat().st_size != view['png']['bytes'] or
            (reported_hash and digest(png) != reported_hash.lower())):
        raise ValueError('PNG did not match the scene receipt')
    shutil.copyfile(png,evidence/'colour.png')
    frame = read_frame(evidence,refs,{})
    if frame['draws'] and not frame['ids'].any():
        raise RuntimeError('Draw coverage unavailable; check shader diagnostics or camera')
    paths = list(frame['assets'])
    if mod is not None:
        paths.extend(row['fileName'] for row in files)
    frame['providers'] = {}
    plugins = []
    missing = []
    for offset in range(0,len(paths),250):
        answer = await mo('mo2_assets_resolve',profile=folder.name,include_archives=True,
                          collect_losers=mod is None, virtual_paths=paths[offset:offset+250])
        missing.extend(answer.get('missing', []))
        for row in answer['sources']:
            win = row.get('winner') or {}
            path = row['logical'].lower()
            if path in frame['assets']:
                frame['assets'][path].update(mod=win.get('mod'),archive=win.get('archive'))
                if mod is None and win:
                    if row.get('error'):
                        raise RuntimeError(f'Incomplete provider chain: {path}: {row["error"]}')
                    providers = [win, *row.get('losers', [])]
                    frame['providers'][path] = [{k:p[k] for k in ('mod','kind','archive','priority') if k in p}
                                                 for p in providers]
            elif win.get('mod')==mod:
                plugins.append(next(f['fileName'] for f in files if f['fileName'].lower()==path))
    frame.update(files=files,plugins=plugins,owner=owner,camera=view['camera'],
                 window=view.get('near_window'),png=png,receipt=dict(sha256=digest(png),
                 session=sid,requested=request,files=len(files),mod_plugins=plugins,unresolved_assets=missing,
                 scene_skipped=view.get('package',{}).get('skipped'),lod_degradation=view.get('lod_degradation')))
    return frame


def camera_key(camera):
    return {k:camera.get(k) for k in ('eye','look_at','up','span','fov') if k in camera}


def publish(out, off, on, mod, threshold, *, conflict=None):
    if (camera_key(off['camera'])!=camera_key(on['camera']) or off['owner']!=on['owner'] or
            off['window']!=on['window']):
        raise ValueError('Cameras, parent record or near windows differ; cannot compare')
    result,heat=compare(off,on,mod,threshold)
    result.update(schema='bgs-mod-visual-comparison/v1',camera=on['camera'],
                  window=on['window'],before=off['receipt'],after=on['receipt'],
                  interpretation='OFF to ON. Counts intersect changed pixels with visible draw surfaces, unioned across both frames. Rows overlap; not independent causes. Untagged pixels are not assigned.')
    if conflict:
        target = conflict['path']
        result.update(schema='bgs-mod-conflict-preview/v1', selected=conflict,
                      interpretation='Current order to promoted runner-up. The whole mod moves. Pixel counts are overlapping observations, not independent causes.')
        result['selected_pixels'] = next((row['pixels'] for row in result['assets'] if row['path']==target),0)
        result['other_changed_assets'] = [row['path'] for row in result['assets'] if row['path']!=target]
        result['selected_after'] = on['assets'][target]
    shutil.copyfile(off['png'],out/'before.png')
    shutil.copyfile(on['png'],out/'after.png')
    Image.fromarray(heat).save(out/'heatmap.png')
    save(out/'comparison.json',result)
    return result


async def conflict_experiment(mo,root,profile,shot,out,threshold,target=None):
    async with temporary_profile(mo,root,profile) as folder:
        current = await shot(folder,True)
        rows = visible(current)
        summary = dict(schema='bgs-visible-conflicts/v1', profile=profile, camera=current['camera'],
                       window=current['window'], frame=current['receipt'], conflicts=rows,
                       interpretation='Visible near-object draws, ranked by covered pixels. Multiple bindings on the same surface overlap. Archive-only conflicts cannot be reordered in the left pane.')
        save(out/'conflicts.json',summary)
        if not target:
            shutil.copyfile(current['png'],out/'current.png')
            return {'report':str(out/'conflicts.json'),'visible_conflicts':len(rows)}
        await _closed(mo,folder.name)
        changed,selected = await preview(mo,folder,current,target,shot)
        result = publish(out,current,changed,selected['runner_up'],threshold,conflict=selected)
        return {'report':str(out/'comparison.json'),'visible_conflicts':len(rows),
                'changed_pixels':result['changed_pixels'],'selected_pixels':result['selected_pixels']}


async def run(root, profile, mod, request, out, threshold, target=None):
    root = root.resolve(strict=True)
    out = out.resolve()
    if out.is_relative_to(root) or not out.parent.is_dir():
        raise ValueError('Choose a new directory outside the instance under an existing parent')
    out.mkdir()
    work=out/('run-'+uuid.uuid4().hex)
    work.mkdir()
    identity = _ordinary(work)
    env=runtime(work)
    if not all(Path(env.get(key,'')).is_file() for key in ('BGS_XEDIT_STOCK_EXECUTABLE','BGS_MO2_DESKTOP_LAUNCHER','BGS_SCENE_GODOT')):
        raise RuntimeError('Configure the managed xEdit executable, desktop launcher and Godot first')
    async with server('mo2-mcp',env) as mo:
        async def shot(folder,enabled):
            return await capture(mo,env.copy(),root,folder,mod,work/('enabled' if enabled else 'disabled'),request)
        if mod is None:
            receipt = await conflict_experiment(mo,root,profile,shot,out,threshold,target)
        else:
            on,off=await experiment(mo,root,profile,mod,shot)
            result=publish(out,off,on,mod,threshold)
            receipt={'report':str(out/'comparison.json'),'changed_pixels':result['changed_pixels'],
                     'attributed_pixels':result['attributed_pixels']}
    if _ordinary(work)!=identity or work.resolve()!=work:
        raise RuntimeError('Run root changed; unsafe to clean')
    guard(work)
    shutil.rmtree(work)
    print(json.dumps(receipt,ensure_ascii=False))


def parse_request(raw):
    if not isinstance(raw,dict) or set(raw)-{'cell','worldspace','grid','camera','width','height','objectLod'}:
        raise ValueError('Expected a CELL or WRLD+grid view with a fixed camera')
    if ('cell' in raw)==('grid' in raw) or ('grid' in raw)!=('worldspace' in raw):
        raise ValueError('Supply either cell or worldspace and grid')
    key='cell' if 'cell' in raw else 'worldspace'
    if not re.fullmatch('[0-9a-fA-F]{8}',str(raw[key])):
        raise ValueError('Use an eight-digit hexadecimal CELL or WRLD ID')
    if 'grid' in raw and (len(raw['grid'])!=4 or not all(type(x)==int for x in raw['grid'])):
        raise ValueError('grid must contain four integers')
    camera=raw.get('camera')
    if not isinstance(camera,dict) or not {'eye','look_at','up','fov' if 'grid' in raw else 'span'}<=camera.keys():
        raise ValueError('Use an explicit camera with eye, look_at, up and fov (exterior) or span (interior)')
    return raw


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root',type=Path,required=True)
    parser.add_argument('--profile',required=True)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--mod', help='Exact enabled MO2 mod name for an OFF/ON comparison')
    mode.add_argument('--conflicts', action='store_true', help='Rank visible multi-provider assets')
    mode.add_argument('--promote', metavar='DATA_PATH', help='Preview the second loose provider of one visible conflict')
    parser.add_argument('--view',required=True,type=Path,help='JSON CELL or worldspace/grid with explicit camera')
    parser.add_argument('--out',required=True,type=Path,help='New directory outside the MO2 instance')
    parser.add_argument('--threshold',type=int,choices=range(255),metavar='0..254',default=8)
    args=parser.parse_args()
    try:
        view=parse_request(json.loads(args.view.read_text(encoding='utf-8-sig')))
        asyncio.run(run(args.root,args.profile,args.mod,view,args.out,args.threshold,args.promote))
    except Exception as error:
        # The stdio SDK nests ordinary refusals in AnyIO task groups. Keep the
        # concrete error (permission, missing master, failed restoration) visible.
        def reasons(exc):
            if isinstance(exc, BaseExceptionGroup):
                return [message for nested in exc.exceptions for message in reasons(nested)]
            return [str(exc)]
        print(json.dumps({'ok':False, 'errors':reasons(error)},ensure_ascii=False),file=sys.stderr)
        sys.exit(1)
