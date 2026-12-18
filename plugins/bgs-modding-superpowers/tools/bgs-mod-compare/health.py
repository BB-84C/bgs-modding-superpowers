"""Read MO2, xEdit and one real scene and publish a Chinese health report."""
import argparse
import asyncio
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import uuid

import numpy as np
from PIL import Image

from compare import (LAUNCHER, capture, close_organizer, parse_request, runtime, save,
                     server, temporary_profile, visible)
from managed import _name, _ordinary, guard
from comparison import file_slots


DEFAULT_VIEWS = {
    'fallout4': {'cell':'00001E53', 'camera':{'eye':[1230,-318,144],
                 'look_at':[1098,-324,143], 'up':[0,0,1], 'span':190}},
    'skyrimse': {'worldspace':'0000003C', 'grid':[4,-12,6,-10], 'objectLod':True,
                 'camera':{'eye':[22950,620,44500], 'look_at':[22176,100,45867],
                           'up':[0,1,0], 'fov':65}},
}


def light_plugins(files):
    return sum(len(key)==5 and key.startswith('FE') for key in file_slots(files))


def plugin_check(result):
    scanned = result.get('scannedCount',0)
    enabled = result.get('enabledCount',0)
    missing = []
    for warning in result.get('warnings',[]):
        masters = sorted(set(warning.get('missingMasters') or []))
        if masters:
            missing.append({'plugin':warning['plugin'],'masters':masters})
    state = 'warning' if missing else 'checked'
    failure = result.get('pollFailed')
    if failure or not scanned or scanned < enabled:
        state = 'unavailable'
    return dict(state=state,scanned=scanned,enabled=enabled,missing=missing,error=failure)


def _logical(value):
    if not isinstance(value,str):
        return ''
    logical = value.strip(' \t\r\n\'"').replace('\\','/').lower()
    if not re.fullmatch(r'(meshes|textures|materials)/[^:*?<>|\x00-\x1f]+',logical):
        return ''
    if any(part in ('','.','..') for part in logical.split('/')):
        return ''
    return logical


def degraded_rows(view):
    if 'exterior_skips' not in view:
        return (view.get('cell') or {}).get('degraded',[])
    rows = []
    for line in view['exterior_skips']:
        model, _, tail = line.partition(':')
        code, _, detail = tail.partition(':')
        rows.append(dict(logical_nif=model,reason=code or 'unknown',detail=detail))
    return rows


def asset_findings(view, no_provider):
    # An early extraction miss, or an unrecognized shader, is not proof of a
    # missing game file. Require both final export rejection and a second VFS read.
    candidates = {_logical(p) for p in (view.get('assets') or {}).get('unresolved',[])}
    rejected = {}
    unsupported = 0
    for item in degraded_rows(view):
        if item.get('reason') != 'missing_asset':
            unsupported += 1
            continue
        match = re.search(r'Required resource is missing:\s*(.+?)\s*$',item.get('detail',''))
        path = _logical(match[1] if match else '')
        if not path:
            continue
        candidates.add(path)
        row = rejected.setdefault(path,dict(path=path,placements=0,models=[]))
        if item.get('instances') is None:
            row['placements'] = None  # exterior ledger reports paths, not instance counts
        elif row['placements'] is not None:
            row['placements'] += item['instances']
        row['models'].append(item.get('logical_nif'))
    candidates.discard('')
    found = set(rejected) & no_provider
    initial = (view.get('zeroConfig',{}).get('assets') or {}).get('missing')
    if initial is None and view.get('asset_resolutions'):
        rollup = view['asset_resolutions']
        initial = rollup['requested'] - rollup['materialized']
    # Terrain is also an ordinary mesh directory. Match tile *names* rather
    # than hiding every authored asset under that parent as generated output.
    tile = re.compile(r'(?:meshes|textures)/terrain/.+\.\d+\.-?\d+\.-?\d+(?:_n)?\.(?:bto|btt|btr|dds)')
    generated = {p for p in found if '/facegendata/facegeom/' in p or tile.fullmatch(p) or
                 p.startswith(('meshes/scol/','textures/dyndolod/','meshes/dyndolod/'))}
    return dict(initial_missing=initial,unsupported=unsupported,exterior='worldspace' in view,
                lod_degradation=view.get('lod_degradation'),asset_resolutions=view.get('asset_resolutions'),
                generated=[rejected[k] for k in sorted(generated)],
                confirmed=sorted((rejected[k] for k in found-generated),key=lambda row:(-(row['placements'] or 0),row['path'])),
                unconfirmed=sorted(candidates-found))


async def record_check(inspect, refs, top, sample):
    # Audit likely overrides first, never replace a native verdict with a
    # heuristic. The cap applies to actual calls, not to the user's load order.
    def order(key):
        source = (refs[key].get('source') or '').casefold()
        return (not source or source == key.rsplit(':',1)[0], key)
    report = dict(available=len(refs),checked=0,errors=0,breaking=[],limited=False)
    for key in sorted(refs,key=order)[:sample]:
        row = refs[key]
        try:
            # The stable key is case-folded for comparing profiles; LOAD001
            # checks the exact loaded filename. Use the winning record's locator.
            if not row.get('source'):
                raise RuntimeError('没有可供 xEdit 核对的胜出插件名')
            result = await inspect(file=row['source'],formId=row['form'])
        except RuntimeError as error:
            report['errors'] += 1
            report.setdefault('first_error',str(error)[:300])
            if report['errors'] >= 3:
                break
            continue
        report['checked'] += 1
        if result.get('verdict') != 'breaking':
            continue
        report['breaking'].append(dict(record=key, form=row['form'],source=row.get('source'),
                                      raw=result.get('rawStatus'),participants=result.get('participants',[])))
        if len(report['breaking']) >= top:
            break
    report['limited'] = report['checked'] != len(refs)
    return report


def highlights(frame, rows):
    paths = {row['path'] for row in rows}
    hit = [index for index,(_,bound) in frame['draws'].items() if paths.intersection(bound)]
    mask = np.isin(frame['ids'],hit)
    image = frame['pixels'].astype('float32')
    image[mask] = image[mask] * 0.5 + np.array([126,75,6])
    image[~mask] *= 0.45
    return image.astype('uint8')


def summary_text(data,top):
    def label(s):
        if s == '<game data>':
            return '游戏原始数据'
        return str(s).replace('`','').replace('\r',' ').replace('\n',' ')
    status = data.get('status',{})
    plug = data.get('plugins',{})
    records = data.get('records',{})
    assets = data.get('assets',{})
    dialogs = status.get('blockingDialogs',[])
    out = [f"# 整合包体检 · {label(data.get('instance','MO2'))} · {label(data['profile'])}", '',
           f"启用模组：{status.get('counts',{}).get('mods_enabled','未读取')}。场景：{label(data.get('cell','未选定'))}。",
           '插件依赖检查针对启用列表；记录、模型和纹理只检查本次取景区域，不是整包稳定性保证。','']
    issues = []
    for item in dialogs:
        issues.append(f"MO2 阻塞弹窗：{label(item.get('title'))}，{label(item.get('body'))}")
    for warning in plug.get('missing',[]):
        issues.append(f"`{label(warning['plugin'])}` 缺少前置：{label('、'.join(warning['masters']))}")
    if issues:
        out += ['## 优先处理：启动或依赖阻塞','',*['- '+item for item in issues],'']
    if data.get('issues') or plug.get('state') not in ('checked','warning') or not status.get('blockingDialogsState',{}).get('available'):
        out += ['## 未完成的检查','']
        out.extend('- '+label(x) for x in data.get('issues',[]))
        if plug.get('state') not in ('checked','warning'):
            out.append('- 缺前置检查未完成；不能据此认定依赖齐全。'+label(plug.get('error') or ''))
        if not status.get('blockingDialogsState',{}).get('available'):
            out.append('- 当前没有可用的弹窗探测回执。')
        out.append('')
    if records.get('breaking'):
        out += ['## 需核对：xEdit 判为 breaking 的记录','',
                '这是 xEdit 冲突级别，不是已证实的崩溃。先核对最后覆盖者是否符合预期。','']
        out.extend(f"- `{label(row['record'])}` · {label(row.get('raw'))}，来源 {label(row.get('source'))}" for row in records['breaking'][:top]);out.append('')
    if assets.get('confirmed'):
        out += ['## 预览限制：导出跳过的资源','',
                '下列引用在导出和 MO2 归档查询中均未解析，不代表整合包安装有误。','']
        for row in assets['confirmed']:
            affected = (f"涉及 {row['placements']} 次放置" if row['placements'] is not None
                        else f"涉及 {len(set(row['models']))} 个模型")
            out.append(f"- `{label(row['path'])}` · {affected}")
            if row.get('possible_cause'):
                out.append('  - 可能原因：'+label(row['possible_cause']))
            elif row['path'].endswith(('_m.dds','_s.dds','_g.dds')):
                out.append('  - 可能是预览器把可选材质贴图当作必需资源。仅凭文件名无法确定用途，不判定为模组缺件。')
        out.append('')
    out += ['## 检查范围与结果','']
    if status.get('blockingDialogsState',{}).get('available'):
        out.append(f'- MO2 当前阻塞弹窗：{len(dialogs)} 个。')
    if plug:
        out.append(f"- 缺前置检查：{plug['scanned']}/{plug['enabled']}，报告 {len(plug['missing'])} 个插件。")
    if records:
        out.append(f"- xEdit 抽查 {records['checked']}/{records['available']} 条场景 REFR；列出 {len(records['breaking'])} 条 breaking，查询失败 {records['errors']} 条。")
    if (status.get('game') or '').lower()=='skyrimse':
        if 'light_plugins' in data:
            out.append(f"- xEdit 加载 {data['frame']['files']} 个插件，其中 {data['light_plugins']} 个使用 FE 轻量槽位（按实际槽位，不按扩展名）。")
        out.append('- 预览资源查询范围包括 BSA；本次未运行游戏，不判断 SKSE 插件能否加载。')
    if assets:
        label_count = assets['initial_missing'] if assets['initial_missing'] is not None else '未提供'
        if assets.get('exterior'):
            out.append(f"- 外景资源探测中有 {label_count} 项未物化，可能含候选路径及 LOD 生成件；不等于缺件。最终导出跳过且 MO2 未找到的常规资源 {len(assets['confirmed'])} 项。")
            if assets.get('lod_degradation'):
                out.append('- 预览器无法读取本配置的远景瓦片，远景回退至游戏归档；近景仍取自所选配置。')
        else:
            out.append(f"- 首次物化未命中 {label_count} 项；最终导出跳过且 MO2 未找到的常规资源 {len(assets['confirmed'])} 项。")
        if assets.get('generated'):
            out.append(f"- 另有 {len(assets['generated'])} 项生成资源（如面部或组合模型）未解析，单凭路径不能判断安装有错，详见诊断 JSON。")
        out.append(f"- 另有 {assets['unsupported']} 条非缺件跳过和 {len(assets['unconfirmed'])} 条未双重确认的路径；均不当作安装故障。")
    if 'conflicts' in data:
        rows=data['conflicts']
        out += ['',f'## 信息：本机位的可见覆盖（{len(rows)} 项）','',
                '覆盖通常是作者有意安排，不计作故障。以下为绑定表面可见像素，可能重叠，不可相加。橙色图只突出列出的表面。','']
        def provider(item):
            archive = item.get('archive')
            return label(item['mod']) + (f"（`{label(archive)}`）" if archive else '')
        for row in rows[:top]:
            losers = row.get('losers') or [{'mod':row['runner_up']}]
            tail = f" 等 {len(losers)} 个来源" if len(losers)>1 else ''
            out.append(f"- {row['pixels']:,} 像素 · `{label(row['path'])}`：{provider(row['winner'])} 胜出，覆盖 {provider(losers[0])}{tail}。")
        out += ['','![场景原图](scene.png)','![可见覆盖](coverage.png)']
    return '\n'.join(out)+'\n'


def state_summary(status):
    return {key:status.get(key) for key in ('game','counts','detection','broker_connected',
            'blockingDialogs','blockingDialogsState','permission_ceiling')}


async def inspect_profile(mo,root,folder,env,request,work,out,report,top,sample):
    # Bring up the owned clone with the same supervisor used by xEdit, so
    # missing-master checks run *before* xEdit tries to load broken plugins.
    journal=work/'organizer'
    journal.mkdir()
    env['BGS_MO2_PROFILE_STATE_DIR']=str(journal)
    # PowerShell's redirected console bytes follow the host code page. The
    # per-run supervisor journal is UTF-8 and binds this process to its token.
    process=subprocess.run(['pwsh','-NoProfile','-NonInteractive','-File',
                            str(LAUNCHER/'mo2-profile-launch.ps1'),'-Action','Ensure',
                            '-Mo2Root',str(root),'-Profile',folder.name,'-Restore','yes'],
                           env=env,timeout=220,capture_output=True,
                           creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
    receipts=[f for f in journal.glob('*/ready.json') if re.fullmatch('[0-9a-f]{32}',f.parent.name)]
    if len(receipts)!=1:
        detail=(process.stderr or process.stdout).decode('utf-8',errors='replace')[:400]
        raise RuntimeError('没有唯一的受管 MO2 启动回执：'+detail)
    ready=receipts[0]
    launch=json.loads(ready.read_text(encoding='utf-8-sig'))
    if not launch.get('ok') or launch.get('leaseToken')!=ready.parent.name or launch.get('reused') or launch.get('profile')!=folder.name:
        report['status']=state_summary(await mo('mo2_status',profile=folder.name))
        raise RuntimeError('MO2 未能以受管临档启动：'+str(launch.get('error') or '未取得实例所有权'))
    failed=False
    try:
        binding=await mo('mo2_session',mo2Root=str(root),profile=folder.name)
        current=await mo('mo2_status')
        report['status']=state_summary(current)
        if (not binding.get('pipeConnected') or not current.get('broker_connected') or
                current['detection'].get('mo2_pid')!=launch['pid'] or current['profile']!=folder.name):
            raise RuntimeError('无法证实当前实例、PID 和临时配置一致，未扫描插件')
        report['plugins']=plugin_check((await mo('mo2_plugin_warnings'))['pluginWarnings'])
        if current.get('blocked_by_dialog') or report['plugins']['missing']:
            report['issues'].append('存在阻塞弹窗或缺少前置，未尝试加载 xEdit 或渲染。')
            return

        async def audit(inspect,refs,view):
            report['records']=await record_check(inspect,refs,top,sample)
            candidates=asset_findings(view,set())['unconfirmed']
            missing=set()
            for i in range(0,len(candidates),250):
                result=await mo('mo2_assets_resolve',profile=folder.name,include_archives=True,
                                virtual_paths=candidates[i:i+250])
                missing.update(row['logical'] for row in result['sources'] if not row.get('winner') and not row.get('error'))
            report['assets']=asset_findings(view,missing)
            # Keep the renderer's reasons available for diagnosis, separate
            # from the short, confirmed-missing list in the human report.
            report['degraded']=degraded_rows(view)
            if 'worldspace' in view:
                actors=(view.get('roster') or {}).get('actors') or []
                report['actor_preview']=[{
                    'achr':actor.get('achr'), 'position':actor.get('translation'),
                    'degraded':actor.get('degraded'),
                    'parts':[{key:part.get(key) for key in ('part','model','exported')}
                             for part in actor.get('parts',[])]
                } for actor in actors if isinstance(actor,dict)]

        frame=await capture(mo,env.copy(),root,folder,None,work/'sample',request,audit=audit)
        report['frame']=frame['receipt']
        if current['game'].lower()=='skyrimse':
            report['light_plugins']=light_plugins(frame['files'])
        report['conflicts']=visible(frame)
        shutil.copyfile(frame['png'],out/'scene.png')
        Image.fromarray(highlights(frame,report['conflicts'][:top])).save(out/'coverage.png')
    except BaseException as error:
        failed=True
        raise
    finally:
        # Never destroy recovery state on an abnormal daemon exit.
        if failed and list(Path(env['BGS_XEDIT_SESSION_REGISTRY']).glob('xs_*.json')):
            raise RuntimeError('xEdit 会话尚未确认关闭，保留临档与受管启动回执：'+str(journal))
        close_organizer(folder,env)
        await mo('mo2_session',mo2Root=str(root),profile=folder.name)


async def run(root,profile,out,request,top,sample):
    _name(profile)
    root=root.resolve(strict=True)
    out=out.resolve()
    if out.is_relative_to(root) or not out.parent.is_dir():
        raise ValueError('请选择实例外的新输出目录')
    out.mkdir()
    work=out/('run-'+uuid.uuid4().hex)
    work.mkdir()
    identity=_ordinary(work)
    report=dict(schema='bgs-modpack-health/v1',instance=root.name,profile=profile,issues=[])
    env=runtime(work)
    try:
        async with server('mo2-mcp',env) as mo:
            await mo('mo2_session',mo2Root=str(root),profile=profile)
            status=await mo('mo2_status',profile=profile)
            report['status']=state_summary(status)
            request=request or DEFAULT_VIEWS[status['game'].lower()]
            report['cell']=request.get('cell') or f"{request['worldspace']} {request['grid']}"
            if status.get('detection',{}).get('process_running'):
                report['issues'].append('MO2 正在运行，未关闭或切换它。请在自行关闭后重试完整体检。')
                if status.get('broker_connected') and (await mo('mo2_status'))['profile']==profile:
                    report['plugins']=plugin_check((await mo('mo2_plugin_warnings'))['pluginWarnings'])
            else:
                if not all(Path(env.get(k,'')).is_file() for k in ('BGS_MO2_DESKTOP_LAUNCHER','BGS_XEDIT_STOCK_EXECUTABLE','BGS_SCENE_GODOT')):
                    raise RuntimeError('未配置受管 MO2、xEdit 或 Godot。')
                async with temporary_profile(mo,root,profile) as folder:
                    await inspect_profile(mo,root,folder,env,request,work,out,report,top,sample)
    except Exception as error:
        while isinstance(error,BaseExceptionGroup):
            error=error.exceptions[0]
        if 'authorized T3' in str(error):
            report['issues'].append('完整体检需要已获授权的 MO2 T3（full-control）环境来创建无存档副本；当前权限不足，未修改配置。')
        else:
            report['issues'].append(str(error)[:1200])
    else:
        if _ordinary(work)!=identity or work.resolve()!=work:
            raise RuntimeError('临时目录身份改变，拒绝清理')
        guard(work)
        shutil.rmtree(work)
    save(out/'health.json',report)
    (out/'REPORT.md').write_text(summary_text(report,top),encoding='utf8')
    print(json.dumps(dict(report=str(out/'REPORT.md'),issues=report['issues']),ensure_ascii=False))
    return 1 if report['issues'] else 0


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root',required=True,type=Path)
    parser.add_argument('--profile',required=True)
    parser.add_argument('--out',required=True,type=Path)
    parser.add_argument('--view',type=Path,help='Optional scene JSON. Default: game-specific diagnostic view')
    parser.add_argument('--top',type=int,choices=range(1,51),default=5,metavar='1..50')
    parser.add_argument('--sample',type=int,choices=range(1,501),default=24,metavar='1..500')
    args=parser.parse_args()
    view=parse_request(json.loads(args.view.read_text(encoding='utf-8-sig'))) if args.view else None
    sys.exit(asyncio.run(run(args.root,args.profile,args.out,view,args.top,args.sample)))
