"""NG family acceptance plus one raw BC1 middle-mip causal intervention.

The shared family oracle owns BS100 interpretation; the shared Runner owns all
process/Job supervision. This module never feeds predecoded pixels to native.
"""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import shutil
import struct
import traceback
import uuid

import classic_cli_acceptance as classic

shared=classic.shared

MAGENTA_BLOCK=struct.pack('<HHI',0xf81f,0,0)


def sha(raw):return hashlib.sha256(raw).hexdigest()


def checked_bc1_layout(raw,oracle=None):
    """Strict legacy 2D BC1 chain; offsets come from the actual checked header."""
    assert len(raw)>=128 and raw[:4]==b'DDS ', 'legacy DDS header required'
    word=lambda at:struct.unpack_from('<I',raw,at)[0]
    assert word(4)==124 and word(76)==32 and word(80)==4 and raw[84:88]==b'DXT1', 'legacy BC1 FORMAT required'
    assert word(8)&0x1007==0x1007 and word(108)&0x1000 and word(112)==0, '2D texture header required'
    width,height,count=word(16),word(12),word(28)
    assert width and height and word(24)<=1 and 1<=count<=max(width,height).bit_length(), 'invalid dimensions/mip count'
    assert width<=16384 and height<=16384, 'bounded CPU texture dimensions required'
    levels=[];at=128
    for level in range(count):
        size=max(1,(width+3)//4)*max(1,(height+3)//4)*8
        assert at+size<=len(raw), 'truncated BC1 chain'
        levels.append(dict(level=level,offset=at,bytes=size,width=width,height=height))
        at+=size;width=max(1,width//2);height=max(1,height//2)
    assert at==len(raw), 'BC1 byte closure required'
    if oracle is not None:
        assert len(oracle['mip_levels'])==len(levels)
        for actual,expected in zip(levels,oracle['mip_levels']):
            assert all(actual[k]==expected[k] for k in actual), 'DDS header/raw oracle range mismatch'
            assert sha(raw[actual['offset']:actual['offset']+actual['bytes']])==expected['compressed_sha256']
    return levels


def middle_mip_control(raw,oracle=None):
    levels=checked_bc1_layout(raw,oracle);assert len(levels)>=7, 'need protected lower levels after mip5'
    changed=bytearray(raw)
    for mip in levels[1:6]:
        at,size=mip['offset'],mip['bytes'];changed[at:at+size]=MAGENTA_BLOCK*(size//8)
    changed=bytes(changed)
    return changed,verify_middle_edit(raw,changed)


def verify_middle_edit(original,changed):
    levels=checked_bc1_layout(original);assert checked_bc1_layout(changed)==levels and len(levels)>=7
    assert original[:128]==changed[:128], 'DDS header changed'
    proof=[];changed_levels=[]
    for mip in levels:
        at,size=mip['offset'],mip['bytes'];before=original[at:at+size];after=changed[at:at+size]
        controlled=1<=mip['level']<=5
        assert after==MAGENTA_BLOCK*(size//8) if controlled else after==before, 'middle-mip bytes/protected range mismatch'
        if after!=before:changed_levels.append(mip['level'])
        proof.append(dict(mip,before_sha256=sha(before),after_sha256=sha(after),controlled=controlled))
    assert changed_levels==[1,2,3,4,5], 'not an exact five-middle-mip intervention'
    return {'original_sha256':sha(original),'control_sha256':sha(changed),'header_unchanged':True,
            'changed_levels':changed_levels,'changed_byte_count':sum(a!=b for a,b in zip(original,changed)),
            'constant_block_hex':MAGENTA_BLOCK.hex(),'opaque_rgb':[255,0,255],'mips':proof}


def projected_triangles(data,camera,width,height,texture_size,uv_scale,uv_offset):
    """Affine orthographic UV gradients, independently from source world + camera.

    rho=max(length(dUV/dx in texels),length(dUV/dy in texels)); LOD=log2(rho).
    No perspective, anisotropy, shader displacement, bias, or mirrored worlds are
    supported by this oracle. D3D's approximate LOD is guarded by +/-0.25 mip.
    """
    assert camera['projection']=='orthographic' and camera['vertical_span']>0
    assert shared.world_determinant(data['world'])>0
    right,up,forward=shared.camera_basis(camera);toward=[-v for v in forward]
    points=[shared.matvec(data['world'],p)[:3] for p in data['positions']]
    screen=[]
    for point in points:
        d=shared.subtract(point,camera['target']);factor=height/camera['vertical_span']
        screen.append([width/2+shared.dot(right,d)*factor,height/2-shared.dot(up,d)*factor,shared.dot(forward,d)])
    uvs=[[uv[i]*uv_scale[i]+uv_offset[i] for i in range(2)] for uv in data['uvs']];triangles=[]
    for at in range(0,len(data['indices']),3):
        ids=data['indices'][at:at+3];a,b,c=[points[i] for i in ids]
        if shared.dot(shared.cross(shared.subtract(b,a),shared.subtract(c,a)),toward)<=0:continue
        xyz=[screen[i] for i in ids];uv=[uvs[i] for i in ids]
        (ax,ay,_),(bx,by,_),(cx,cy,_)=xyz;den=(bx-ax)*(cy-ay)-(cx-ax)*(by-ay)
        if abs(den)<1e-9:continue
        dx=[];dy=[]
        for channel in range(2):
            ab=uv[1][channel]-uv[0][channel];ac=uv[2][channel]-uv[0][channel]
            dx.append((ab*(cy-ay)-ac*(by-ay))/den)
            dy.append(((bx-ax)*ac-(cx-ax)*ab)/den)
        footprint=max(math.hypot(*(dx[i]*texture_size[i] for i in range(2))),
                      math.hypot(*(dy[i]*texture_size[i] for i in range(2))))
        if footprint<=0:continue
        triangles.append({'triangle':at//3,'screen':xyz,'uvs':uv,'dUVdx':dx,'dUVdy':dy,
                          'footprint_texels':footprint,'lod':math.log2(footprint)})
    return triangles


def lod_samples(data,camera,width,height,texture_size,uv_scale,uv_offset):
    triangles=projected_triangles(data,camera,width,height,texture_size,uv_scale,uv_offset)
    selected=[];mask=[];outside=[]
    for y in range(2,height,5):
        for x in range(2,width,5):
            hits=[];edge=False
            for tri in triangles:
                (ax,ay,az),(bx,by,bz),(cx,cy,cz)=tri['screen'];px=x+.5;py=y+.5
                den=(by-cy)*(ax-cx)+(cx-bx)*(ay-cy)
                a=((by-cy)*(px-cx)+(cx-bx)*(py-cy))/den
                b=((cy-ay)*(px-cx)+(ax-cx)*(py-cy))/den;c=1-a-b
                distances=[weight*abs(den)/math.hypot(v[0]-u[0],v[1]-u[1]) for weight,u,v in
                           ((a,(bx,by),(cx,cy)),(b,(cx,cy),(ax,ay)),(c,(ax,ay),(bx,by)))]
                distance=min(distances)
                if -3<distance<3:edge=True
                if min(a,b,c)<0:continue
                hits.append((a*az+b*bz+c*cz,tri,distance,[a,b,c]))
            if edge:continue
            if not hits:outside.append([x,y]);continue
            mask.append([x,y]);_,tri,distance,weights=min(enumerate(hits),key=lambda item:(item[1][0],-item[0]))[1]
            lo,hi=tri['lod']-.25,tri['lod']+.25
            if lo<1 or hi>5:continue
            selected.append({'x':x,'y':y,'triangle':tri['triangle'],'lod':tri['lod'],
                'lod_interval':[lo,hi],'floor_mip':math.floor(lo),'ceil_mip':math.ceil(hi),
                'edge_distance_pixels':distance,'uv':[sum(weights[j]*tri['uvs'][j][i] for j in range(3)) for i in range(2)]})
    assert len(selected)>30, 'not enough middle-mip samples; derive and lock an appropriate projection span before rendering'
    return selected,{'triangles':triangles,'geometric_sample_mask':mask,'outside_samples':outside,
        'mask_sha256':sha(json.dumps(mask,separators=(',',':')).encode()),'sample_grid_step':5,
        'lod_uncertainty_mips':.25,'edge_margin_pixels':3,'selected_count':len(selected),
        'scope':'orthographic affine source UV; isotropic MIN_MAG_MIP_LINEAR; no exact hardware LOD claim; both adjacent mips constant'}


def verify_magenta(samples,original,control,width):
    assert len(samples)>30 and len(original)==len(control) and len(control)%(width*4)==0
    rows=[];changed=0
    for sample in samples:
        at=(sample['y']*width+sample['x'])*4;before=list(original[at:at+4]);after=list(control[at:at+4])
        assert after==[255,0,255,255], ('middle-mip RGB mismatch',sample,before,after)
        changed+=before!=after;rows.append(dict(sample,original_rgba=before,control_rgba=after))
    assert changed>30 and changed>=len(samples)*.9, 'original versus controlled colors did not change as predicted'
    return {'checked_samples':len(samples),'changed_samples':changed,'expected_rgba':[255,0,255,255],'samples':rows}


def same_geometry(original,control):
    assert original['asset']['nif']['sha256']==control['asset']['nif']['sha256'], 'NIF identity changed'
    assert classic.geometry_hashes(original)==classic.geometry_hashes(control), 'native sidecar geometry changed'
    assert len(original['asset']['surfaces'])==len(control['asset']['surfaces'])
    for before,after in zip(original['asset']['surfaces'],control['asset']['surfaces']):
        for key in ('block_index','positions','uvs','indices','world_matrix'):
            assert before[key]==after[key], 'source geometry changed: '+key
        assert isinstance(before['material'],dict) and isinstance(after['material'],dict), 'material missing'
        for key in ('uv_scale','uv_offset','wrap_u','wrap_v','two_sided','alpha','alpha_blend','alpha_test','z_write','z_test'):
            assert before['material'][key]==after['material'][key], 'material/projection invariant changed: '+key
    return True


def source_data(oracle):
    _,positions,uvs,indices,normals,world=oracle.values(oracle.fixture)
    return dict(positions=positions,uvs=uvs,indices=indices,normals=normals,world=world)


def cpu_raw_check(fixture,logical,oracle_root):
    """Read only qualified raw bytes; never launch native or write an input PNG."""
    initial=shared.source_hashes(fixture)
    oracle=classic.ClassicOracle(fixture,logical,oracle_root,game='skyrim-ng')
    raw=(fixture/oracle.diffuse).read_bytes();levels=checked_bc1_layout(raw,oracle.dds)
    changed,proof=middle_mip_control(raw,oracle.dds);data=source_data(oracle)
    assert sha(raw)==oracle.qualified['dds_sha256'] and sha(changed)!=sha(raw)
    # Reproduce the default framing from raw-world extents, not a canned bbox.
    right,up,_=shared.camera_basis({'yaw_degrees':35,'pitch_degrees':25})
    points=[shared.matvec(data['world'],p)[:3] for p in data['positions']]
    target=[(min(p[i] for p in points)+max(p[i] for p in points))/2 for i in range(3)]
    extent=lambda axis:max(abs(shared.dot(axis,shared.subtract(p,target))) for p in points)
    span=max(2*extent(up),2*extent(right)/(1280/720),1e-4)*1.2
    camera={'projection':'orthographic','yaw_degrees':35,'pitch_degrees':25,'target':target,'vertical_span':span}
    shader=classic.field_map(oracle.shader)
    scale=classic.field_value(oracle.raw,shader['uvScale']);offset=classic.field_value(oracle.raw,shader['uvOffset'])
    samples,projection=lod_samples(data,camera,1280,720,(levels[0]['width'],levels[0]['height']),scale,offset)
    assert shared.source_hashes(fixture)==initial, 'CPU check changed original input'
    return {'cpu_raw_oracle':'passed','native_execution':False,'graphics_device_created':False,
            'original_hashes_before':initial,'original_hashes_after':shared.source_hashes(fixture),
            'original_nif_sha256':sha(oracle.raw),'middle_mip_transform':proof,'camera':camera,
            'analytic_samples':len(samples),'analytic_projection':projection}


def call_counts(records,positive,negative):
    assert len(records)==positive+negative, ('actual command count',len(records),positive,negative)
    good=sum(r['exit_code']==0 for r in records)
    assert good==positive and len(records)-good==negative
    assert all(r['lifecycle_identity_complete'] and r['job_active_process_zero_observed'] and
               r['final_accounting']['active_processes']==0 for r in records)
    return {'total':len(records),'positive':good,'negative':len(records)-good}


def acceptance(runner,oracle):
    assert oracle.game=='skyrim-ng';start=len(runner.records)
    report=classic.acceptance(runner,oracle)
    report['family_calls']=call_counts(runner.records[start:],8,29)
    work=runner.work;checkpoints=classic.read_json(work/'original-hash-checkpoints.json')
    assert len(checkpoints)==74 and all(c['equal'] for c in checkpoints), 'need fresh 37*2 original hash checkpoints'
    original=shared.frame_readback(work/'original');meta,raw,width,height=original
    data=source_data(oracle);camera=meta['render']['camera'];surface=meta['asset']['surfaces'][0]
    material=surface['material'];tex=surface['diffuse']
    samples,projection=lod_samples(data,camera,width,height,(tex['width'],tex['height']),material['uv_scale'],material['uv_offset'])
    initial=shared.source_hashes(oracle.fixture)
    assert initial==classic.read_json(work/'original-input-hashes.json') and len(initial)==2
    def frozen(label):
        current=shared.source_hashes(oracle.fixture);checkpoints.append({'label':label,'hashes':current,'equal':current==initial})
        shared.save(work/'original-hash-checkpoints.json',checkpoints);assert current==initial, 'original NG source changed'
    root=work/'mip-lower-control-inputs';assert not root.exists();shutil.copytree(oracle.fixture,root)
    texture=root/oracle.diffuse;payload,edit=middle_mip_control(texture.read_bytes(),oracle.dds)
    texture.write_bytes(payload)
    assert shared.digest(root/oracle.logical)==initial[oracle.logical]
    locks=['--target-x',camera['target'][0],'--target-y',camera['target'][1],'--target-z',camera['target'][2],
           '--span',camera['vertical_span'],'--yaw-deg',camera['yaw_degrees'],'--pitch-deg',camera['pitch_degrees']]
    out=work/'mip-lower-control';assert not out.exists();stages=set(work.rglob('.bgs-scene-stage-*'))
    frozen('before-mip-lower-control')
    try:
        result=runner.call('mip-lower-control',['render-asset','--game',oracle.game,'--root',root,'--input',oracle.logical,'--out',out,*locks])
        assert Path(result['output_directory'])==out
        assert shared.digest(out/result['frame']['path'])==result['frame']['sha256']
        assert (out/result['frame']['path']).stat().st_size==result['frame']['size_bytes']
    finally:
        frozen('after-mip-lower-control');assert set(work.rglob('.bgs-scene-stage-*'))==stages, 'owned staging residue'
    frame=shared.frame_readback(out);m,control,w,h=frame;assert (w,h)==(width,height)
    oracle.check_asset(m['asset'],root);same_geometry(meta,m)
    chosen=m['render']['camera'];assert chosen['target_locked'] and chosen['span_locked']
    for key in ('target','vertical_span','yaw_degrees','pitch_degrees','view_clip_matrix','projection_matrix'):
        assert chosen[key]==camera[key], 'camera changed during mip intervention: '+key
    assert m['render']['mode']==meta['render']['mode']=='base-color-local-v1'
    assert m['render']['draws']==meta['render']['draws'], 'draw/sampler/UV/material policy changed'
    controlled=m['asset']['surfaces'][0]['diffuse']
    assert controlled['source']['sha256']==edit['control_sha256']==shared.digest(texture)
    assert controlled['format']=='BC1' and len(controlled['mips'])==10
    for got,want in zip(controlled['mips'],checked_bc1_layout(payload)):
        assert (got['source_offset'],got['size_bytes'],got['width'],got['height'])==(want['offset'],want['bytes'],want['width'],want['height'])
        assert got['row_pitch']==max(1,(want['width']+3)//4)*8
    _,control_projection=lod_samples(source_data(oracle),chosen,w,h,(tex['width'],tex['height']),material['uv_scale'],material['uv_offset'])
    assert control_projection['geometric_sample_mask']==projection['geometric_sample_mask']
    for x,y in projection['outside_samples']:
        at=(y*width+x)*4;assert raw[at:at+4]==control[at:at+4], 'projected exterior changed'
    rgb=verify_magenta(samples,raw,control,width)
    proof={'edit':edit,'projection':projection,'color_proof':rgb,'camera_locked':True,'same_geometry':True,
           'same_geometric_sample_mask':True,'no_original_black_texel_hole_inference':True,
           'original_hash_checkpoints':len(checkpoints),'calls':call_counts(runner.records[start:],9,29)}
    shared.save(work/'mip-lower-control-proof.json',proof);report['lower_mip_control']=proof
    return report


def main():
    p=argparse.ArgumentParser()
    for flag in ('exe','fixture','oracle-root','work-root'):p.add_argument('--'+flag,type=Path,required=True)
    p.add_argument('--input',required=True);a=p.parse_args()
    if os.name!='nt':raise RuntimeError('Windows required before filesystem side effects')
    fixture=a.fixture.resolve(strict=True);root=a.work_root.resolve(strict=True)
    assert root.is_dir() and root!=Path(root.anchor) and not (root.is_relative_to(fixture) or fixture.is_relative_to(root))
    work=root/('ng-'+uuid.uuid4().hex);work.mkdir();before=sorted(p.name for p in Path(root.anchor).iterdir())
    shared.save(work/'drive-root-before.json',before);result={'ok':False,'work':str(work)}
    try:
        oracle=classic.ClassicOracle(fixture,a.input,a.oracle_root.resolve(strict=True),game='skyrim-ng')
        runner=shared.Runner(work,a.exe.resolve(strict=True));result['checks']=acceptance(runner,oracle);result['ok']=True
    except Exception as error:result.update(error=str(error),traceback=traceback.format_exc())
    finally:
        after=sorted(p.name for p in Path(root.anchor).iterdir());shared.save(work/'drive-root-after.json',after)
        result['drive_root_unchanged']=before==after
        if before!=after:result['ok']=False
        shared.save(work/'verification.json',result);print(json.dumps(result,ensure_ascii=False))
    return 0 if result['ok'] else 1


if __name__=='__main__':raise SystemExit(main())
