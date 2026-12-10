"""Controlled same-asset instance acceptance; explicit raw inputs, no scene file.

The old raw oracles and Job/PNG readers are read-only dependencies. Instance
matrices, source identity and depth/color expectations are computed independently
of native instance JSON. One external SF CDB is hashed/read, never copied.
"""
import argparse
import copy
import hashlib
import json
import math
import os
from pathlib import Path
import shutil
import struct
import traceback
import uuid

import cli_acceptance as shared
import classic_cli_acceptance as classic
import starfield_inspection_acceptance as inspection
import starfield_selected_render_acceptance as sf

GAMES={'fallout4':'fo4','skyrim-se-classic':'classic','skyrim-ng':'ng','starfield':'sf'}
SCOPE='controlled-asset-instances'
AUTHORITY='caller-defined-preview-space'
LEFT='left/源';RIGHT='right'
LEGACY_COLORS=((255,32,32),(32,255,32),(32,32,255),(192,192,192))


def read(path):return json.loads(Path(path).read_text(encoding='utf-8'))
def f32(value):return struct.unpack('<f',struct.pack('<f',value))[0]
def close(a,b):sf.close(a,b,2e-5)
def mul(a,b):return sf.multiply(a,b)
def add(a,b):return [x+y for x,y in zip(a,b)]
def scaled(a,s):return [x*s for x in a]


def placement(identifier,t=(0,0,0),r=(0,0,0),s=1):
    return {'id':identifier,'translation':list(t),'rotation':list(r),'scale':s}


def matrix(p):
    """Independent f64 column-vector T*Rz*Ry*Rx*S, then f32 storage."""
    tx,ty,tz=map(f32,p['translation']);rx,ry,rz=[math.radians(f32(x)) for x in p['rotation']];scale=f32(p['scale'])
    assert all(math.isfinite(x) for x in (tx,ty,tz,rx,ry,rz,scale)) and scale>0
    cx,sx,cy,sy,cz,sz=math.cos(rx),math.sin(rx),math.cos(ry),math.sin(ry),math.cos(rz),math.sin(rz)
    x=[1,0,0,0,0,cx,-sx,0,0,sx,cx,0,0,0,0,1]
    y=[cy,0,sy,0,0,1,0,0,-sy,0,cy,0,0,0,0,1]
    z=[cz,-sz,0,0,sz,cz,0,0,0,0,1,0,0,0,0,1]
    value=mul(z,mul(y,x))
    for row in range(3):
        for col in range(3):value[row*4+col]*=scale
    value[3],value[7],value[11]=tx,ty,tz
    return list(map(f32,value))


def instance_arguments(placements):
    result=[]
    for p in placements:result.extend(['--instance',p['id'],*p['translation'],*p['rotation'],p['scale']])
    return result


def arguments(a,*,render=False,root=None,placements=(),out=None,camera=None):
    selected=a.game=='starfield';command=('render-geometry' if selected else 'render-asset') if render else ('inspect-geometry' if selected else 'inspect')
    result=[command,'--game',a.game,'--root',root or a.fixture,'--input',a.input]
    if selected:result.extend(['--cdb',a.cdb,'--geometry-block',a.geometry_block,'--mesh-slot',a.mesh_slot])
    if render:
        assert out is not None;result.extend(['--out',out])
        if camera is not None:result.extend(sf.camera_arguments(camera))
    return result+instance_arguments(placements)


def bounds(models):
    points=[shared.matvec(m['world'],p)[:3] for m in models for p in m['positions']]
    assert points
    return {'min':[min(p[i] for p in points) for i in range(3)],'max':[max(p[i] for p in points) for i in range(3)]}


def expanded(models,placements):
    result=[]
    for instance_index,p in enumerate(placements):
        transform=matrix(p)
        for source_index,source in enumerate(models):
            item=dict(source,world=[f32(v) for v in mul(transform,source['world'])],
                      instance_index=instance_index,source_surface_index=source_index,instance_id=p['id'])
            result.append(item)
    return result


def layout(models):
    box=bounds(models);center=[(box['min'][i]+box['max'][i])/2 for i in range(3)]
    radius=math.dist(box['min'],box['max'])/2;assert radius>0
    right,up,forward=shared.camera_basis({'yaw_degrees':35,'pitch_degrees':25})
    left=placement(LEFT,add(scaled(center,-1),scaled(right,-2*radius)))
    other=placement(RIGHT,add(scaled(center,-1),scaled(right,2*radius)))
    translate=copy.deepcopy(other);translate['translation']=add(translate['translation'],add(scaled(right,.3*radius),scaled(up,.1*radius)))
    rotate=copy.deepcopy(other);rotate['rotation']=[12,-9,17]
    scale=copy.deepcopy(other);scale['scale']=1.2
    return {'base':[left,other],'translation':[left,translate],'rotation':[left,rotate],'scale':[left,scale],
            'reorder':[other,left],'delete':[left],'center':center,'radius':radius,'basis':[right,up,forward]}


def fitted_camera(models):
    box=bounds(models);target=[(box['min'][i]+box['max'][i])/2 for i in range(3)]
    cam={'projection':'orthographic','target':target,'yaw_degrees':35,'pitch_degrees':25}
    right,up,_=shared.camera_basis(cam)
    points=[shared.matvec(m['world'],p)[:3] for m in models for p in m['positions']]
    extent=lambda axis:max(abs(shared.dot(axis,shared.subtract(p,target))) for p in points)
    cam['vertical_span']=max(2*extent(up),2*extent(right)/(1280/720),1e-4)*1.2
    return cam


class SourceOracle:
    def __init__(self,a,asset):
        self.a=a;self.asset=asset;self.models=[]
        assert asset['game']==a.game
        if a.game in ('skyrim-se-classic','skyrim-ng'):
            oracle=classic.ClassicOracle(a.fixture,a.input,a.oracle_root,game=a.game)
            oracle.check_asset(asset,a.fixture,original=True)
            _,positions,uvs,indices,normals,world=oracle.values(a.fixture)
            self.models=[dict(positions=positions,uvs=uvs,indices=indices,normals=normals,world=world)]
        elif a.game=='starfield':
            oracle=sf.RawOracle(a.fixture,a.input,a.cdb,a.geometry_block,a.mesh_slot,a.oracle_root,a.mesh_reader,a.material_oracle)
            self.models=[oracle.check(asset,a.fixture,original=True)]
        else:
            fields=shared.check_oracle(asset,a.oracle_root);raw=(a.fixture/a.input).read_bytes()
            blocks={b['block']:b for b in fields['nodes']+fields['shapes']}
            for surface,shape in zip(asset['surfaces'],fields['shapes']):
                desc=shape['descriptor'];stride=desc['stride'];start=shape['vertex_data_offset']
                positions=[list(struct.unpack_from('<3e',raw,start+i*stride)) for i in range(shape['vertices'])]
                uvs=[list(struct.unpack_from('<2e',raw,start+i*stride+desc['offsets']['uv'])) for i in range(shape['vertices'])]
                normals=[[v/255*2-1 for v in raw[start+i*stride+desc['offsets']['normal']:start+i*stride+desc['offsets']['normal']+3]] for i in range(shape['vertices'])]
                indices=list(struct.unpack_from('<'+'H'*(shape['triangles']*3),raw,shape['index_data_offset']))
                world=sf.IDENTITY[:];chain=list(reversed(shape['parent_chain_child_to_root']))
                for j,index in enumerate(chain):
                    node=blocks[index];values=struct.unpack_from('<13f',raw,node['transform']['offset']);world=mul(world,sf.matrix_from_raw(values))
                    if j+1<len(chain):assert chain[j+1] in [struct.unpack_from('<I',raw,c['offset'])[0] for c in node['children']]
                close(surface['world_matrix'],world)
                material=surface['material'];mf=read(a.oracle_root/'material-fieldmaps'/(Path(material['source']['logical_path']).stem+'.json'))
                fmap={f['name']:f for f in mf['fields']};payload=Path(material['source']['physical_path']).read_bytes()
                value=lambda key:struct.unpack_from('<f',payload,fmap[key]['offset'])[0]
                assert material['uv_scale']==[value('fUScale'),value('fVScale')]
                assert material['uv_offset']==[value('fUOffset'),value('fVOffset')]
                self.models.append(dict(positions=positions,uvs=uvs,indices=indices,normals=normals,world=world))
        assert len(self.models)==asset['surface_count']==(2 if a.game=='fallout4' else 1)
        for source,surface in zip(self.models,asset['surfaces']):
            source.update(material=copy.deepcopy(surface['material']),block_index=surface['block_index'])
            sf.verify_numeric(surface,source)
        q=read(a.qualification/'source-summary.json')[GAMES[a.game]]
        assert q['source_surface_count']==len(self.models)
        actual=bounds(self.models)
        for key in ('min','max'):close(actual[key],q['bounds'][key])
        for source,surface,qualified in zip(self.models,asset['surfaces'],q['surfaces']):
            close(source['world'],qualified['world_matrix'])
            assert source['block_index']==qualified['block_index'] and len(source['positions'])==qualified['vertices'] and len(source['indices'])==qualified['indices']
            assert surface['diffuse']['source']['sha256']==qualified['diffuse_source']['sha256']
            assert sum(m['size_bytes'] for m in surface['diffuse']['mips'])==qualified['texture_bytes']

    def sources(self,root):
        result=[]
        for source in self.asset['required_files']:
            original=Path(source['physical_path']).resolve()
            physical=root/original.relative_to(self.a.fixture) if original.is_relative_to(self.a.fixture) else original
            result.append(dict(source,physical_path=str(physical),sha256=inspection.digest(physical),size=physical.stat().st_size))
        return result


def verify_instance_data(data,source,placements,root):
    """Exact typed-header-derived JSON expectations; never infer source worlds."""
    preview=data['instance_preview'];asset=data['asset'];count=len(source.models)
    assert preview['scope']==SCOPE and preview['coordinate_authority']==AUTHORITY and preview['same_asset_repeated'] is True
    assert preview['matrix_convention']=='row-major storage, column vectors; world=placement*source_world; T*Rz*Ry*Rx*S'
    if isinstance(source,SourceOracle):assert asset['game']==source.a.game
    assert preview['source_surface_count']==count and preview['instance_count']==len(preview['placements'])==len(placements)
    assert len(preview['surface_sources'])==len(placements)*count
    models=expanded(source.models,placements)
    assert asset['surface_count']==len(asset['surfaces'])==len(models)
    assert preview['surface_count']==len(models)
    assert asset['metadata']['scope']==SCOPE and asset['metadata']['coordinate_authority']==AUTHORITY
    assert asset['metadata']['same_asset_repeated'] is True and 'source_metadata' in asset['metadata']
    expected_sources=source.sources(root)
    assert asset['required_files']==expected_sources
    assert asset['nif']==next(s for s in expected_sources if s['logical_path']==source.a.input)
    for index,(got,p) in enumerate(zip(preview['placements'],placements)):
        assert got['id']==p['id'] and got['instance_index']==index;close(got['placement_matrix'],matrix(p))
    shader_keys=('uv_scale','uv_offset','wrap_u','wrap_v','alpha','alpha_blend','alpha_test','two_sided','z_write','z_test','root_template','diffuse_logical')
    for draw,(surface,model,mapping) in enumerate(zip(asset['surfaces'],models,preview['surface_sources'])):
        i,j=model['instance_index'],model['source_surface_index'];original=source.asset['surfaces'][j]
        assert mapping['instance_index']==i and mapping['source_surface_index']==j
        assert mapping['surface_index']==draw and mapping['instance_id']==model['instance_id']
        close(mapping['source_world'],source.models[j]['world'])
        close(mapping['world_matrix'],model['world'])
        assert surface['block_index']==original['block_index'] # repeated blocks are legal; not instance IDs
        sf.verify_numeric(surface,model)
        assert all(surface['material'][k]==original['material'][k] for k in shader_keys)
        for key in ('material','diffuse'):
            original_source=original[key]['source'];wanted=next(s for s in expected_sources if s['logical_path']==original_source['logical_path'])
            assert surface[key]['source']==wanted
        texture=surface['diffuse'];payload=Path(texture['source']['physical_path']).read_bytes() if isinstance(source,SourceOracle) else None
        if payload is not None:
            assert texture['raw_header_hex']==payload[:texture['header_bytes']].hex()
            if root!=source.a.fixture:
                if source.a.game=='starfield':sf.check_dx10(payload,texture)
                else:
                    assert texture['format']=='RGBA8' and texture['width']==texture['height']==64 and texture['header_bytes']==128
                    assert len(texture['mips'])==1 and texture['mips'][0]['source_offset']==128 and len(payload)==128+64*64*4
    if isinstance(source,SourceOracle) and source.a.game=='starfield':
        kept=asset['metadata']['source_metadata'];assert kept['scene_scope']=='selected-geometry-only' and kept['whole_weapon_claim'] is False
    actual=bounds(models);assert asset['world_bounds']['valid']
    for key in ('min','max'):close(asset['world_bounds'][key],actual[key])
    assert asset['vertex_count']==sum(len(m['positions']) for m in models)
    assert asset['triangle_count']==sum(len(m['indices'])//3 for m in models)
    return models


def verify_sidecars(meta,directory,models):
    assert len(meta['native_sidecars'])==len(models)
    paths=[]
    for draw,(row,model) in enumerate(zip(meta['native_sidecars'],models)):
        assert row['surface_index']==draw and row['block_index']==model['block_index']
        assert row['instance_id']==model['instance_id'] and row['instance_index']==model['instance_index']
        assert row['source_surface_index']==model['source_surface_index']
        for key,suffix in (('vertices','vertices.f32le'),('indices','indices.u32le')):
            desc=row[key];assert desc['path']=='surface-'+str(draw)+'.'+suffix
            path=directory/desc['path'];assert path.parent==directory and inspection.digest(path)==desc['sha256']
            paths.append(path)
        vertices=[list(v) for v in struct.iter_unpack('<5f',(directory/row['vertices']['path']).read_bytes())]
        indices=[v[0] for v in struct.iter_unpack('<I',(directory/row['indices']['path']).read_bytes())]
        assert [v[:3] for v in vertices]==model['positions'] and [v[3:] for v in vertices]==model['uvs'] and indices==model['indices']
    assert len(paths)==len(set(paths)) and len(list(directory.glob('surface-*')))==len(paths)


def source_front(model,camera):
    """Per-Surface winding proof; an individually back-facing Surface is legal.

    Unlike the old single-Surface SF fixture helper, visibility is required by
    the aggregate instance pixel gate, not independently for every source draw.
    All evaluable authored normal/cross signs are still checked without tolerance.
    """
    assert shared.world_determinant(model['world'])>0
    points=[shared.matvec(model['world'],p)[:3] for p in model['positions']]
    eye=scaled(shared.camera_basis(camera)[2],-1);front=[];back=[];degenerate=[];cosines=[]
    for at in range(0,len(model['indices']),3):
        ids=model['indices'][at:at+3];a,b,c=[model.get('positions_q',model['positions'])[i] for i in ids]
        source_cross=shared.cross(shared.subtract(b,a),shared.subtract(c,a))
        if shared.dot(source_cross,source_cross)==0:degenerate.append(at//3);continue
        a,b,c=[model['positions'][i] for i in ids];cross=shared.cross(shared.subtract(b,a),shared.subtract(c,a))
        normal=[sum(model['normals'][i][k] for i in ids) for k in range(3)]
        denominator=math.sqrt(shared.dot(cross,cross)*shared.dot(normal,normal));assert denominator>0
        cosine=shared.dot(cross,normal)/denominator;assert cosine>0, ('raw winding/packed normal contradiction',model['block_index'],at//3,cosine)
        cosines.append(cosine);a,b,c=[points[i] for i in ids]
        (front if shared.dot(shared.cross(shared.subtract(b,a),shared.subtract(c,a)),eye)>0 else back).append(at//3)
    return {'front':front,'back':back,'degenerate':degenerate,'cosines':cosines}


def sample_grid(models,camera,width=1280,height=720,step=4):
    """Finite source-triangle candidates with globally shared depth, no shader reference."""
    hits={};boundary=set();boxes={}
    for draw,model in enumerate(models):
        material=model['material'];proof=source_front(model,camera);points=sf.project(model,camera,width,height)
        xs=[v[0] for v in points];ys=[v[1] for v in points]
        box=[min(xs),min(ys),max(xs),max(ys)]
        identifier=model['instance_id'];previous=boxes.get(identifier,box)
        boxes[identifier]=[min(previous[0],box[0]),min(previous[1],box[1]),max(previous[2],box[2]),max(previous[3],box[3])]
        uv=[[p[i]*material['uv_scale'][i]+material['uv_offset'][i] for i in range(2)] for p in model['uvs']]
        for triangle in proof['front']+(proof['back'] if material['two_sided'] else []):
            ids=model['indices'][3*triangle:3*triangle+3];xyz=[points[i] for i in ids];tex=[uv[i] for i in ids]
            (ax,ay,az),(bx,by,bz),(cx,cy,cz)=xyz;den=(by-cy)*(ax-cx)+(cx-bx)*(ay-cy)
            if abs(den)<1e-10:continue
            dx=[((tex[1][k]-tex[0][k])*(cy-ay)-(tex[2][k]-tex[0][k])*(by-ay))/den for k in range(2)]
            dy=[((bx-ax)*(tex[2][k]-tex[0][k])-(cx-ax)*(tex[1][k]-tex[0][k]))/den for k in range(2)]
            rho=max(math.hypot(*dx),math.hypot(*dy))*64
            lo_x=max(0,math.floor(min(p[0] for p in xyz)-3));hi_x=min(width-1,math.ceil(max(p[0] for p in xyz)+3))
            lo_y=max(0,math.floor(min(p[1] for p in xyz)-3));hi_y=min(height-1,math.ceil(max(p[1] for p in xyz)+3))
            for y in range(2+max(0,math.ceil((lo_y-2)/step))*step,hi_y+1,step):
                for x in range(2+max(0,math.ceil((lo_x-2)/step))*step,hi_x+1,step):
                    a=((by-cy)*(x+.5-cx)+(cx-bx)*(y+.5-cy))/den;b=((cy-ay)*(x+.5-cx)+(ax-cx)*(y+.5-cy))/den;c=1-a-b
                    distance=min(weight*abs(den)/math.hypot(v[0]-u[0],v[1]-u[1]) for weight,u,v in
                        ((a,(bx,by),(cx,cy)),(b,(cx,cy),(ax,ay)),(c,(ax,ay),(bx,by))))
                    key=(x,y)
                    if -2<distance<2:boundary.add(key)
                    if min(a,b,c)<0:continue
                    row={'instance_id':identifier,'source_surface_index':model['source_surface_index'],'draw':draw,
                         'triangle':triangle,'depth':a*az+b*bz+c*cz,'uv':[a*tex[0][i]+b*tex[1][i]+c*tex[2][i] for i in range(2)],
                         'rho':rho,'material':material,'x':x,'y':y}
                    hits.setdefault(key,[]).append(row)
    winners={}
    for key,rows in hits.items():
        if key not in boundary:winners[key]=min(enumerate(rows),key=lambda v:(v[1]['depth'],-v[0]))[1]
    return winners,{k:v for k,v in hits.items() if k not in boundary},boxes,boundary


def color(row,palette):
    uv=[value%1 if row['material']['wrap_u' if i==0 else 'wrap_v'] else min(max(value,0),1-1e-9) for i,value in enumerate(row['uv'])]
    margin=(2+row['rho'])/64
    if row['rho']>4 or any(min(abs(v-edge) for edge in (0,.5,1))<=margin for v in uv):return None
    return palette[(2 if uv[1]>=.5 else 0)+(1 if uv[0]>=.5 else 0)]


def score_pixels(raw,winners,all_hits,boundary,palette,width=1280,height=720):
    counts={};proof=[]
    for key,row in winners.items():
        x,y=key;at=(y*width+x)*4;rgb=list(raw[at:at+3]);assert any(rgb), ('nonblack checker hole',key,row)
        expected=color(row,palette)
        if expected is None:continue
        assert max(abs(v-w) for v,w in zip(rgb,expected))<=2, ('source UV/depth checker mismatch',row,rgb,expected)
        counts[row['instance_id']]=counts.get(row['instance_id'],0)+1;proof.append(dict(row,material=None,expected_rgb=expected,actual_rgb=rgb))
    for y in range(2,height,4):
        for x in range(2,width,4):
            if (x,y) not in all_hits and (x,y) not in boundary:
                assert raw[(y*width+x)*4:(y*width+x)*4+3]==b'\0\0\0', ('checker outside source coverage',x,y)
    assert sum(counts.values())>30, ('insufficient scored pixels',counts)
    return {'counts':counts,'samples':proof}


def overlap_plan(models,plan,camera,palette):
    right,_,forward=plan['basis'];center=plan['center'];radius=plan['radius']
    projected=[shared.dot(right,shared.matvec(m['world'],p)[:3]) for m in models for p in m['positions']]
    width=max(projected)-min(projected);best=None
    for fraction in (.1,.2,.3,.4):
        front=placement(LEFT,add(scaled(center,-1),add(scaled(right,-width*fraction/2),scaled(forward,-2*radius))))
        back=placement(RIGHT,add(scaled(center,-1),add(scaled(right,width*fraction/2),scaled(forward,2*radius))))
        placements=[front,back] # near-first: later far draws must LOSE, ruling out painter-only output
        winners,hits,boxes,boundary=sample_grid(expanded(models,placements),camera);selected=[]
        for key,winner in winners.items():
            by_id={}
            for row in hits[key]:
                old=by_id.get(row['instance_id'])
                if old is None or row['depth']<old['depth']:by_id[row['instance_id']]=row
            if set(by_id)!={LEFT,RIGHT}:continue
            a,b=by_id[LEFT],by_id[RIGHT];ca,cb=color(a,palette),color(b,palette)
            if ca is not None and cb is not None and ca!=cb and a['depth']+radius*.1<b['depth']:
                assert winner['instance_id']==LEFT and a['draw']<b['draw']
                selected.append({'key':list(key),'near':dict(a,material=None),'far':dict(b,material=None),'near_rgb':ca,'far_rgb':cb})
        item={'placements':placements,'samples':selected,'fraction':fraction}
        if best is None or len(selected)>len(best['samples']):best=item
    assert best is not None and len(best['samples'])>10, ('insufficient depth/color discriminating overlap samples',len(best['samples']) if best else 0)
    return best


def assert_disjoint(boxes):
    a,b=boxes[LEFT],boxes[RIGHT]
    assert a[2]+4<b[0] or b[2]+4<a[0] or a[3]+4<b[1] or b[3]+4<a[1], ('left/right projections overlap',boxes)


def unchanged_left(before,after,box,width=1280,height=720):
    checked=0
    for y in range(max(0,math.floor(box[1])-2),min(height,math.ceil(box[3])+3)):
        x0=max(0,math.floor(box[0])-2);x1=min(width,math.ceil(box[2])+3);at=(y*width+x0)*4;end=(y*width+x1)*4
        assert before[at:end]==after[at:end], ('unchanged left ROI pixels changed',y)
        checked+=x1-x0
    assert checked>100;return checked


def negative_groups():
    good=['unit',0,0,0,0,0,0,1];cases=[('short',good[:-1]),('long',good+[9]),('duplicate',good+['--instance',*good]),
        ('empty',['',*good[1:]]),('c0',['bad\x01id',*good[1:]]),('del',['bad\x7fid',*good[1:]]),('c1',['bad\x85id',*good[1:]]),
        ('idlong',['x'*257,*good[1:]]),('number',[good[0],'nope',*good[2:]])]
    for name,index,value in [('nanT',1,'nan'),('infT',1,'inf'),('neginfT',1,'-inf'),('nanR',4,'nan'),('nanS',7,'nan'),('zeroS',7,0),('negativeS',7,-1)]:
        values=good[:];values[index]=value;cases.append((name,values))
    cases.append(('emptygroup',[]))
    # The first group already receives its --instance prefix from the caller.
    cases.append(('limit',['id0',*good[1:],*sum((['--instance','id'+str(i),*good[1:]] for i in range(1,65)),[])]))
    assert len(cases)==18
    return [(name,['--instance',*values],'resource_limit' if name=='limit' else 'invalid_arguments') for name,values in cases]


def output_preflight(work):
    path=work/('.bgs-scene-stage-'+'0'*32)/'surface-4095.vertices.f32le'
    units=len(str(path).encode('utf-16-le'))//2
    if units>239:raise ValueError('instance output stage exceeds 239 UTF-16 units before mkdir: '+str(units))
    return {'maximum_utf16_units':units,'limit':239,'path':str(path)}


def checked_write(work,path,payload):
    path=path.resolve(strict=False);work=work.resolve(strict=True)
    assert path.is_relative_to(work) and path!=work and path.parent.is_dir()
    assert len(str(path).encode('utf-16-le'))//2<=239
    path.write_bytes(payload)


def copy_control(work,fixture):
    root=work/'raw';assert root.parent==work and not root.exists()
    files=[p for p in fixture.rglob('*') if p.is_file()]
    for p in files:
        destination=root/p.relative_to(fixture)
        assert destination.resolve(strict=False).is_relative_to(work.resolve(strict=True))
        assert len(str(destination).encode('utf-16-le'))//2<=239
    root.mkdir()
    for p in files:
        destination=root/p.relative_to(fixture);destination.parent.mkdir(parents=True,exist_ok=True)
        checked_write(work,destination,p.read_bytes())
    return root


def negative_requests(a,work,placements,control):
    missing=work/'unopened';base_args=arguments(a,render=True,root=missing,out=work/'bad')
    rows=[('n-'+label,base_args+tokens,error) for label,tokens,error in negative_groups()]
    one=instance_arguments([placement('valid')])
    rows.extend(('no-'+command,[command,*one],'invalid_arguments') for command in ('caps','help','inspect-material','inspect-mesh'))
    values={'--game':a.game,'--root':missing,'--input':a.input,'--out':work/'bad','--device':'warp','--width':1280,'--height':720,
            '--yaw-deg':35,'--pitch-deg':25,'--target-x':0,'--target-y':0,'--target-z':0,'--span':1}
    if a.game=='starfield':values.update({'--cdb':a.cdb,'--geometry-block':a.geometry_block,'--mesh-slot':a.mesh_slot})
    for flag,value in values.items():
        argv=base_args[:]
        if flag not in argv:argv.extend([flag,value])
        rows.append(('dup-'+flag[2:],argv+[flag,value,*one],'invalid_arguments'))
    unsafe=arguments(a,placements=placements);unsafe[unsafe.index('--input')+1]='../escape.nif'
    rows.append(('unsafe',unsafe,'unsafe_path'))
    destinations=[('old',work/'b','output_exists'),('root',control,'unsafe_path'),('inside',control/'new','unsafe_path'),
                  ('ancestor',work,'unsafe_path'),('input',control/a.input,'unsafe_path')]
    if a.game=='starfield':destinations.extend([('cdb-parent',a.cdb.parent,'unsafe_path'),('cdb-inside',a.cdb.parent/('ip-'+uuid.uuid4().hex[:12]),'unsafe_path')])
    rows.extend(('out-'+label,arguments(a,render=True,root=control,placements=placements,out=out),error) for label,out,error in destinations)
    rows.extend([('hardware',base_args+one+['--device','hardware'],'unsupported_feature'),('unknown',base_args+one+['--bogus','x'],'invalid_arguments')])
    assert len(rows)==(48 if a.game=='starfield' else 43) and len({r[0] for r in rows})==len(rows)
    return rows


def acceptance(runner,a):
    work=runner.work;manifest=read(a.qualification/'preflight.json');alias=GAMES[a.game]
    assert read(a.qualification/'state.json')['status']=='passed'
    assert a.fixture==Path(manifest['fixtures'][alias]).resolve()
    initial=shared.source_hashes(a.fixture)
    assert all(manifest['protected'][str((a.fixture/p).resolve())]==h for p,h in initial.items())
    cdb_hash=inspection.digest(a.cdb) if a.game=='starfield' else None
    if cdb_hash:assert manifest['protected'][str(a.cdb)]==cdb_hash
    checkpoints=[];shared.save(work/'source-before.json',initial)
    def call(label,argv,error=None,**kw):
        def frozen(phase):
            current=shared.source_hashes(a.fixture);cdb=inspection.digest(a.cdb) if cdb_hash else None
            checkpoints.append({'label':label,'phase':phase,'hashes':current,'cdb_sha256':cdb,'equal':current==initial and cdb==cdb_hash})
            shared.save(work/'source-checkpoints.json',checkpoints);assert current==initial and cdb==cdb_hash
        frozen('before');stages=set(work.rglob('.bgs-scene-stage-*'))
        previous={str(p):shared.source_hashes(p) for p in work.iterdir() if p.is_dir() and (p/'frame.json').exists()}
        parent=sorted(p.name for p in a.cdb.parent.iterdir()) if cdb_hash else None
        try:
            value=runner.call(label,argv,error,**kw)
            if error:assert value['error']['code']==error
            return value
        finally:
            frozen('after');assert stages==set(work.rglob('.bgs-scene-stage-*'))
            assert all(shared.source_hashes(Path(p))==h for p,h in previous.items()), 'old frame modified'
            if parent is not None:assert parent==sorted(p.name for p in a.cdb.parent.iterdir())
    original=call('src',arguments(a));inspection.cpu_audit(original,runner.exe)
    assert 'instance_preview' not in original
    source=SourceOracle(a,original['asset']);plan=layout(source.models)
    for label,placements in [('id',[placement('Identity/用户')]),('two',plan['base'])]:
        value=call(label,arguments(a,placements=placements));inspection.cpu_audit(value,runner.exe)
        verify_instance_data(value,source,placements,a.fixture)
    def render(label,placements,root,camera=None,**kw):
        out=work/label;result=call(label,arguments(a,render=True,root=root,placements=placements,out=out,camera=camera),**kw)
        assert Path(result['output_directory'])==out
        assert inspection.digest(out/result['frame']['path'])==result['frame']['sha256']
        frame=shared.frame_readback(out);meta,raw,w,h=frame;assert (w,h)==(1280,720)
        assert meta['instance_preview']==result['instance_preview'] and meta['scene_scope']==SCOPE
        if a.game=='starfield':assert meta['whole_weapon_claim'] is False
        models=verify_instance_data(meta,source,placements,root);verify_sidecars(meta,out,models)
        chosen=meta['render']['camera']
        if camera is not None:
            assert chosen['target_locked'] and chosen['span_locked'];close(chosen['target'],camera['target'])
            assert chosen['vertical_span']==camera['vertical_span'] and chosen['yaw_degrees']==camera['yaw_degrees'] and chosen['pitch_degrees']==camera['pitch_degrees']
        return frame,models
    baseline,_=render('o',plan['base'],a.fixture);camera=baseline[0]['render']['camera']
    control=copy_control(work,a.fixture)
    assert shared.source_hashes(control)==initial
    for surface in source.asset['surfaces']:
        relative=surface['diffuse']['source']['logical_path']
        checked_write(work,control/relative,sf.checker_dds() if a.game=='starfield' else shared.checker_dds())
    palette=sf.CHECKER_RGB if a.game=='starfield' else LEGACY_COLORS
    def scored(label,placements,**kw):
        frame,models=render(label,placements,control,camera,**kw)
        winners,hits,boxes,boundary=sample_grid(models,camera);score=score_pixels(frame[1],winners,hits,boundary,palette)
        if label!='h':assert set(score['counts'])=={p['id'] for p in placements} and all(n>30 for n in score['counts'].values())
        shared.save(work/(label+'-proof.json'),{'placements':placements,'camera':camera,'bounds':boxes,'checker':score})
        return frame,winners,boxes
    base,winners,boxes=scored('b',plan['base']);assert_disjoint(boxes);proofs={}
    for label,name in [('t','translation'),('r','rotation'),('s','scale')]:
        frame,_,new_boxes=scored(label,plan[name]);assert_disjoint(new_boxes);close(new_boxes[LEFT],boxes[LEFT])
        assert new_boxes[RIGHT]!=boxes[RIGHT]
        same=unchanged_left(base[1],frame[1],boxes[LEFT]);changed=sum(base[1][i:i+4]!=frame[1][i:i+4] for i in range(0,len(base[1]),4))
        assert changed>30;proofs[name]={'left_roi_unchanged_pixels':same,'changed_pixels':changed,'source_world_composition_checked':True}
    order,_,_=scored('q',plan['reorder']);assert order[1]==base[1]
    removed,_,removed_boxes=scored('d',plan['delete']);unchanged_left(base[1],removed[1],boxes[LEFT]);assert set(removed_boxes)=={LEFT}
    right_samples=[key for key,row in winners.items() if row['instance_id']==RIGHT]
    assert len(right_samples)>30
    for x,y in right_samples:assert removed[1][(y*1280+x)*4:(y*1280+x)*4+3]==b'\0\0\0'
    overlap=overlap_plan(source.models,plan,camera,palette)
    overlap_frame,_,_=scored('h',overlap['placements'])
    for row in overlap['samples']:
        x,y=row['key'];rgb=overlap_frame[1][(y*1280+x)*4:(y*1280+x)*4+3]
        assert max(abs(v-w) for v,w in zip(rgb,row['near_rgb']))<=2 and list(rgb)!=list(row['far_rgb'])
    shared.save(work/'overlap-depth-proof.json',overlap)
    moved=work/'原生-é';moved.mkdir();exe=moved/'bgs-scene.exe';checked_write(work,exe,runner.exe.read_bytes())
    env={k:v for k,v in runner.env.items() if k.upper() not in ('PYTHONPATH','PYTHONHOME','VIRTUAL_ENV','CONDA_PREFIX')}
    env['PATH']=str(Path(os.environ['SystemRoot'])/'System32')
    relocation,_=render('z',plan['base'],a.fixture,camera,exe=exe,env=env)
    assert relocation[1]==baseline[1] and list(moved.iterdir())==[exe]
    # Admission cases use absent inputs to prove rejection precedes resource IO.
    for label,argv,error in negative_requests(a,work,plan['base'],control):
        output=Path(argv[argv.index('--out')+1]) if '--out' in argv else None
        existed=output.exists() if output else None;call(label,argv,error)
        if output is not None:assert output.exists()==existed
    assert not (work/'bad').exists()
    negatives=48 if cdb_hash else 43;assert len(runner.records)==12+negatives
    assert sum(r['exit_code']==0 for r in runner.records)==12 and len(checkpoints)==2*len(runner.records)
    assert all(r['lifecycle_identity_complete'] and r['job_active_process_zero_observed'] and r['final_accounting']['active_processes']==0 for r in runner.records)
    return {'calls':{'positive':12,'negative':negatives,'total':len(runner.records)},'frames':9,'source_surface_count':len(source.models),
            'independence':proofs,'reorder_rgba_equal':True,'deleted_right_samples':len(right_samples),'overlap_discriminating_samples':len(overlap['samples']),
            'same_exe_relocation':True,'original_black_texels_not_holes':True,'schema_authority':'frozen instances.hpp typed member names; exact, no alias guessing'}


def parser():
    p=argparse.ArgumentParser()
    p.add_argument('--game',choices=list(GAMES),required=True)
    for flag in ('exe','fixture','oracle-root','qualification','work-root'):p.add_argument('--'+flag,type=Path,required=True)
    p.add_argument('--input',required=True)
    for flag in ('cdb','mesh-reader','material-oracle'):p.add_argument('--'+flag,type=Path)
    p.add_argument('--geometry-block',type=int);p.add_argument('--mesh-slot',type=int,default=0)
    return p


def main():
    a=parser().parse_args()
    if os.name!='nt':raise RuntimeError('Windows required before filesystem side effects')
    for key in ('fixture','oracle_root','qualification','work_root','exe'):setattr(a,key,getattr(a,key).resolve(strict=True))
    a.input=sf.logical(a.input)
    if a.game=='starfield':
        assert all((a.cdb,a.mesh_reader,a.material_oracle)) and a.geometry_block is not None;a.cdb=a.cdb.resolve(strict=True)
    assert a.work_root.is_dir() and a.work_root!=Path(a.work_root.anchor)
    assert not (a.work_root.is_relative_to(a.fixture) or a.fixture.is_relative_to(a.work_root))
    if a.cdb:assert not (a.work_root.is_relative_to(a.cdb.parent) or a.cdb.parent.is_relative_to(a.work_root))
    work=a.work_root/('i-'+uuid.uuid4().hex[:16]);preflight=output_preflight(work);work.mkdir()
    roots={work.anchor,Path(os.environ['SystemRoot']).anchor};entries=lambda:{r:sorted(p.name for p in Path(r).iterdir()) for r in roots}
    before=entries();shared.save(work/'root-before.json',before);shared.save(work/'output-preflight.json',preflight);result={'ok':False,'work':str(work)}
    try:
        runner=shared.Runner(work,a.exe);result['checks']=acceptance(runner,a);result['ok']=True
    except Exception as error:result.update(error=str(error),traceback=traceback.format_exc())
    finally:
        after=entries();shared.save(work/'root-after.json',after);result['roots_unchanged']=before==after
        if before!=after:result['ok']=False
        shared.save(work/'verification.json',result);print(json.dumps(result,ensure_ascii=False))
    return 0 if result['ok'] else 1


if __name__=='__main__':raise SystemExit(main())
