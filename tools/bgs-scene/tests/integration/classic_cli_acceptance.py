"""Independent classic raw-asset acceptance. No game discovery or runtime decoder.

Pass --exe, --fixture, --input, --oracle-root and an existing owned --work-root.
Python supervises the native program and reads its evidence after completion.
The original may contain black texels: only the positive checker is a coverage
oracle. No renderer front-face label is used to decide source front/back.
"""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path, PureWindowsPath
import shutil
import struct
import traceback
import uuid

import cli_acceptance as shared


def logical_path(value):
    value=value.replace('\\','/').lower()
    assert value and not PureWindowsPath(value).is_absolute() and not PureWindowsPath(value).drive
    assert all(p not in ('','.','..') for p in value.split('/')) and ':' not in value
    return value


def read_json(path):return json.loads(path.read_text(encoding='utf-8'))


def field_map(block):
    values={f['name']:f for f in block['fields']}
    assert len(values)==len(block['fields']), 'duplicate oracle field name'
    return values


def field_value(raw,field):
    at,width,kind=field['offset'],field['length'],field['kind']
    payload=raw[at:at+width];assert len(payload)==width
    if kind in ('ASCII','string-bytes'):return payload.rstrip(b'\0').decode('utf-8')
    base=kind.split('[')[0];count=int(kind.split('[')[1][:-1]) if '[' in kind else 1
    assert struct.calcsize('<'+base)*count==width, ('oracle kind/width',field)
    values=list(struct.unpack('<'+base*count,payload))
    return values if '[' in kind else values[0]


def local_matrix(raw,block):
    fields=field_map(block)
    t=field_value(raw,fields['translation']);r=field_value(raw,fields['rotation']);s=field_value(raw,fields['scale'])
    return [r[0]*s,r[1]*s,r[2]*s,t[0],r[3]*s,r[4]*s,r[5]*s,t[1],
            r[6]*s,r[7]*s,r[8]*s,t[2],0,0,0,1]


def multiply(a,b):return [sum(a[4*r+k]*b[4*k+c] for k in range(4)) for r in range(4) for c in range(4)]


def assert_close(a,b,tolerance=1e-5):
    assert len(a)==len(b) and all(math.isclose(x,y,rel_tol=tolerance,abs_tol=tolerance) for x,y in zip(a,b)), (a,b)


def metadata_records(value):
    if isinstance(value,dict):
        if all(k in value for k in ('source_offset','width','value')):yield value
        for child in value.values():yield from metadata_records(child)
    elif isinstance(value,list):
        for child in value:yield from metadata_records(child)


def verify_metadata_fields(metadata,raw,fields):
    """Compare source ranges and typed values, allowing split vector components.

    String readers may report one length+payload field instead of two fields.
    This is a representation allowance, never a missing-field allowance.
    """
    records=list(metadata_records(metadata));by_name={f['name']:f for f in fields}
    for r in records:
        if 'raw_bits' in r:
            assert r['width'] and r['width']%4==0
            bits=list(struct.unpack_from('<'+'I'*(r['width']//4),raw,r['source_offset']))
            assert r['raw_bits']==(bits[0] if len(bits)==1 else bits), 'metadata float bits do not match raw source'
    for f in fields:
        at,width=f['offset'],f['length']
        if width==0:continue # Empty-slot identity is checked separately.
        exact=[r for r in records if r['source_offset']==at and r['width']==width]
        expected=field_value(raw,f)
        if any(r['value']==expected for r in exact):continue
        # Length-prefixed source strings may be one recorded wire field.
        payload_field=by_name.get(f['name'][:-7]) if f['name'].endswith('.length') else f if f['kind']=='string-bytes' else None
        if payload_field is not None:
            start=payload_field['offset']-4;length=struct.unpack_from('<I',raw,start)[0]
            assert length==payload_field['length']
            if any(r['source_offset']==start and r['width']==4+length and r['value']==field_value(raw,payload_field) for r in records):continue
        base=f['kind'].split('[')[0]
        if base in ('f','e','I','i','H','B','Q'):
            unit=struct.calcsize('<'+base);covered=set()
            for r in records:
                lo,n=r['source_offset'],r['width']
                if not n or lo<at or lo+n>at+width or n%unit or (lo-at)%unit:continue
                values=list(struct.unpack_from('<'+base*(n//unit),raw,lo))
                expected_part=values[0] if n==unit else values
                if r['value']==expected_part:covered.update(range(lo,lo+n))
            if covered==set(range(at,at+width)):continue
        raise AssertionError('classic metadata lacks accurate complete source field: '+str(
            {'name':f['name'],'offset':at,'width':width,'kind':f['kind'],'expected':expected}))
    return len(fields)


def qualification_view(game,qualified,fields):
    """In-memory family view only; never rewrite provenance or infer runtime."""
    if game not in ('skyrim-se-classic','skyrim-ng'):raise ValueError('Unsupported BS100 oracle game: '+game)
    if game=='skyrim-se-classic':
        assert qualified['schema']=='classic-fixture-qualification/v1'
        return qualified
    assert qualified['origin']['input_line']=='NG', 'explicit NG source qualification required'
    roots=field_map({'fields':fields['footer']})['roots']['value']
    assert len(roots)==1, 'qualified family fixture requires one explicit source root'
    material=qualified['material']
    return {'origin':qualified['origin'],'nif_sha256':qualified['nif']['identity']['sha256'],
            'dds_sha256':qualified['diffuse']['identity']['sha256'],
            'linkage':{'node':roots[0],'shape':material['shape']['index'],'shader':material['shader_index'],
                       'texture_set':material['texture_set'],'path':logical_path(material['texture_slots'][0])},
            'texture':{'last_mip':qualified['diffuse']['last_mip']}}


def source_manifest(oracle,game,origin=None):
    if game=='skyrim-se-classic':return read_json(oracle/'source-ref/source-manifest.json')
    policy=read_json(oracle/'source-policy.json')
    assert policy['origin']==origin, 'NG source policy origin mismatch'
    reference=policy['manifest'];path=Path(reference['path'])
    if not path.is_absolute():path=oracle/path
    payload=path.read_bytes()
    assert hashlib.sha256(payload).hexdigest()==reference['sha256'], 'NG source manifest SHA mismatch'
    return json.loads(payload.decode('utf-8'))


class ClassicOracle:
    def __init__(self,fixture,logical,oracle,game='skyrim-se-classic'):
        if game not in ('skyrim-se-classic','skyrim-ng'):raise ValueError('Unsupported BS100 oracle game: '+game)
        self.game=game
        self.fixture=fixture.resolve(strict=True);self.logical=logical_path(logical);self.oracle=oracle.resolve(strict=True)
        self.qualification=read_json(oracle/('qualification.json' if game=='skyrim-ng' else 'main-qualification.json'))
        self.fields=read_json(oracle/'nif-fieldmap.json');self.geometry=read_json(oracle/'geometry-oracle.json')
        self.qualified=qualification_view(game,self.qualification,self.fields)
        self.dds_header=read_json(oracle/'dds-header.json');self.dds=read_json(oracle/'dds-oracle.json')
        self.manifest=read_json(oracle/'fixture-manifest.json')
        self.node_proof=read_json(oracle/'node-effects-proof.json')
        self.source_manifest=source_manifest(oracle,game,self.qualified.get('origin'))
        self.blocks={b['index']:b for b in self.fields['blocks']}
        self.header=field_map(self.fields['header'])
        self.node=self.blocks[self.qualified['linkage']['node']]
        self.shape=self.blocks[self.qualified['linkage']['shape']]
        self.shader=self.blocks[self.qualified['linkage']['shader']]
        self.texset=self.blocks[self.qualified['linkage']['texture_set']]
        self.diffuse=logical_path(self.qualified['linkage']['path'])
        self.raw=(self.fixture/self.logical).read_bytes()
        assert hashlib.sha256(self.raw).hexdigest()==self.qualified['nif_sha256']==self.fields['source_sha256']
        assert shared.digest(self.fixture/self.diffuse)==self.qualified['dds_sha256']
        ddsraw=(self.fixture/self.diffuse).read_bytes()
        assert ddsraw[:128].hex()==self.dds_header['raw_header_hex'] and ddsraw[:4]==b'DDS '
        assert len(self.dds['mip_levels'])==self.dds_header['mip_count']
        at=128;w,h=self.dds_header['width'],self.dds_header['height']
        for level,mip in enumerate(self.dds['mip_levels']):
            size=max(1,(w+3)//4)*max(1,(h+3)//4)*8
            assert (mip['offset'],mip['bytes'],mip['width'],mip['height'])==(at,size,w,h)
            assert hashlib.sha256(ddsraw[at:at+size]).hexdigest()==mip['compressed_sha256']
            if game=='skyrim-ng':
                summary=self.qualification['diffuse']['per_mip_summary'][level]
                assert all(summary[k]==mip[k] for k in ('level','offset','bytes','width','height'))
            at+=size;w=max(1,w//2);h=max(1,h//2)
        assert at==len(ddsraw) and self.dds['mip_levels'][-1]['width']==self.qualified['texture']['last_mip'][0]
        if game=='skyrim-ng':
            assert self.manifest['origin']==self.qualified['origin'], 'NG asset manifest origin mismatch'
            files=self.manifest['assets']
            expected={logical_path(f['virtual_path']):f['payload']['sha256'] for f in files}
            assert len(expected)==len(files)==2
            for f in files:assert (self.fixture/logical_path(f['virtual_path'])).stat().st_size==f['payload']['bytes']
            q=self.qualification
            assert len(self.raw)==q['nif']['identity']['bytes'] and len(ddsraw)==q['diffuse']['identity']['bytes']
            assert len(self.dds['mip_levels'])==len(q['diffuse']['per_mip_summary'])==q['diffuse']['mips']
            assert (self.dds_header['width'],self.dds_header['height'])==(q['diffuse']['width'],q['diffuse']['height'])
            assert (self.geometry['vertex_count'],self.geometry['triangle_count'])==(q['nif']['vertex_count'],q['nif']['triangle_count'])
        else:expected={logical_path(f['virtual_path']):f['sha256'] for f in self.manifest['files']}
        assert shared.source_hashes(self.fixture)==expected
        assert len(self.raw)==self.fields['fully_partitioned_bytes'] and self.fields['unclaimed_bytes']==0
        for block in [self.fields['header'],*self.fields['blocks'],{'fields':self.fields['footer']}]:
            for f in block['fields']:assert field_value(self.raw,f)==f['value'], ('raw oracle mismatch',f['name'])
        assert self.node_proof['status']=='source-confirmed' and self.node_proof['nif_sha256']==self.qualified['nif_sha256']
        assert self.node_proof['real_sample']['count_offset']==field_map(self.node)['numEffects']['offset']
        assert self.source_manifest['files'], 'pinned source evidence inventory is absent'
        desc=self.fields['descriptor'];word=struct.unpack_from('<Q',self.raw,desc['offset'])[0]
        assert word==desc['value'] and (word&15)*4==desc['stride']
        assert (word>>(4*1+2))&0x3c==desc['attribute_offsets']['uv']
        assert (word>>(4*3+2))&0x3c==desc['attribute_offsets']['normal']
        assert self.geometry['vertex_count']==field_value(self.raw,field_map(self.shape)['numVertices'])
        assert self.geometry['triangle_count']==field_value(self.raw,field_map(self.shape)['numTriangles'])
        assert field_map(self.shape)['numTriangles']['kind']=='H'

    def values(self,root):
        raw=(root/self.logical).read_bytes();f=field_map(self.shape)
        vertices=field_value(raw,f['numVertices']);triangles=field_value(raw,f['numTriangles'])
        desc=self.fields['descriptor'];stride=(struct.unpack_from('<Q',raw,desc['offset'])[0]&15)*4
        positions=[];uvs=[];normals=[]
        for i in range(vertices):
            position=f['vertex['+str(i)+'].position'];uv=f['vertex['+str(i)+'].uv'];normal=f['vertex['+str(i)+'].normal']
            assert position['offset']==desc['vertex_start']+i*stride and position['kind']=='f[3]'
            assert uv['offset']-position['offset']==desc['attribute_offsets']['uv'] and uv['kind']=='e[2]'
            assert normal['offset']-position['offset']==desc['attribute_offsets']['normal'] and normal['length']==3
            positions.append(field_value(raw,position));uvs.append(field_value(raw,uv))
            normals.append([x/255*2-1 for x in field_value(raw,normal)])
        indices=field_value(raw,f['triangleIndices']);assert len(indices)==triangles*3
        assert all(0<=x<vertices for x in indices)
        worlds={};visiting=set()
        def visit(index,parent):
            assert index not in visiting and index not in worlds
            visiting.add(index);block=self.blocks[index]
            world=multiply(parent,local_matrix(raw,block));worlds[index]=world
            for child in field_value(raw,field_map(block)['children']) if 'children' in field_map(block) else []:visit(child,world)
            visiting.remove(index)
        identity=[1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1]
        for root_id in field_value(raw,field_map({'fields':self.fields['footer']})['roots']):visit(root_id,identity)
        return raw,positions,uvs,indices,normals,worlds[self.shape['index']]

    def check_asset(self,asset,root,original=False,checker=False):
        raw,positions,uvs,indices,normals,world=self.values(root)
        assert asset['game']==self.game and not asset['unsupported_features']
        assert asset['surface_count']==1 and asset['vertex_count']==len(positions) and asset['triangle_count']==len(indices)//3
        assert asset['metadata']['nif']['bs_version']==field_value(raw,self.header['bsVersion'])
        assert asset['metadata']['nif']['user_version']==field_value(raw,self.header['userVersion'])
        assert len(asset['required_files'])==2
        expected_paths={self.logical,self.diffuse}
        assert {f['logical_path'] for f in asset['required_files']}==expected_paths
        for f in asset['required_files']:
            p=root/f['logical_path'];assert f['size']==p.stat().st_size and f['sha256']==shared.digest(p)
            assert Path(f['physical_path']).resolve()==p.resolve()
        if original:
            assert asset['nif']['sha256']==self.qualified['nif_sha256']
            assert positions==[v['position'] for v in self.geometry['vertices']]
            assert uvs==[v['uv'] for v in self.geometry['vertices']] and indices==self.geometry['indices']
        surface=asset['surfaces'][0];assert surface['block_index']==self.shape['index']
        assert surface['positions']==positions and surface['uvs']==uvs and surface['indices']==indices
        assert_close(surface['world_matrix'],world)
        metadata=surface['metadata'];desc=self.fields['descriptor']
        assert metadata['vertex_data_source_offset']==desc['vertex_start'] and metadata['index_data_source_offset']==desc['index_start']
        assert int(metadata['descriptor']['raw_hex'],16)==desc['value']
        assert metadata['descriptor']['stride']==desc['stride'] and metadata['descriptor']['position_format']=='f32x3'
        assert metadata['descriptor']['uv_format']=='f16x2' and metadata['descriptor']['full_precision'] is desc['full_precision_flag']
        assert metadata['triangle_count_storage']==desc['triangle_count_storage']
        assert metadata['triangle_count_source_offset']==desc['triangle_count_offset']
        assert metadata['descriptor']['offsets']['normal']==desc['attribute_offsets']['normal']
        assert metadata['raw_vertex_bytes_hex']==raw[desc['vertex_start']:desc['index_start']].hex()
        assert metadata['raw_vertex_sha256']==hashlib.sha256(raw[desc['vertex_start']:desc['index_start']]).hexdigest()
        material=surface['material'];m=material['metadata'];shader=field_map(self.shader)
        assert material['source']==asset['nif'] and material['root_template']==''
        assert m['kind']=='embedded_nif_lighting'
        assert m['shader_block_index']==self.shader['index'] and m['texture_set_block_index']==self.texset['index']
        assert field_value(raw,shader['textureSetRef'])==self.texset['index']
        verify_metadata_fields(m,raw,self.shader['fields']);verify_metadata_fields(m,raw,self.texset['fields'])
        slots=m['texture_slots'];assert len(slots)==field_value(raw,field_map(self.texset)['numTextures'])
        texture_fields=field_map(self.texset)
        for ordinal,slot in enumerate(slots):
            field=texture_fields['texture['+str(ordinal)+']'];wire=field_value(raw,field)
            assert slot['ordinal']==ordinal and slot['declared_role'] and slot['consumed'] is (ordinal==0)
            assert slot['path'].replace('\\','/').lower()==wire.replace('\\','/').lower()
            assert slot['source_offset'] in (field['offset']-4,field['offset'])
        assert slots[0]['declared_role'].lower()=='diffuse' and slots[1]['declared_role'].lower()=='normal'
        assert slots[1]['path'] and asset['unconsumed_features'] and not (root/logical_path(slots[1]['path'])).exists()
        assert material['diffuse_logical']==self.diffuse
        assert material['uv_scale']==field_value(raw,shader['uvScale']) and material['uv_offset']==field_value(raw,shader['uvOffset'])
        clamp=field_value(raw,shader['textureClampMode'])
        assert material['wrap_u'] is bool(clamp&2) and material['wrap_v'] is bool(clamp&1)
        assert material['alpha']==field_value(raw,shader['alpha'])==1 and not material['alpha_blend'] and not material['alpha_test']
        assert not material['two_sided'] and material['z_write'] and material['z_test']
        tex=surface['diffuse'];assert tex['source']['logical_path']==self.diffuse
        assert tex['source']['sha256']==shared.digest(root/self.diffuse)
        assert tex['raw_header_hex']==(root/self.diffuse).read_bytes()[:128].hex() and not tex['srgb_tagged']
        if original:
            assert tex['source']['sha256']==self.qualified['dds_sha256']
            assert tex['width']==self.dds_header['width'] and tex['height']==self.dds_header['height']
            assert tex['format']=='BC1' and len(tex['mips'])==self.dds_header['mip_count']
            ddsraw=(root/self.diffuse).read_bytes()
            for got,want in zip(tex['mips'],self.dds['mip_levels']):
                assert (got['source_offset'],got['size_bytes'],got['width'],got['height'])==(want['offset'],want['bytes'],want['width'],want['height'])
                assert got['row_pitch']==max(1,(want['width']+3)//4)*8
                assert hashlib.sha256(ddsraw[want['offset']:want['offset']+want['bytes']]).hexdigest()==want['compressed_sha256']
            assert tex['mips'][-1]['width']==self.qualified['texture']['last_mip'][0]
            assert tex['mips'][-1]['source_offset']+tex['mips'][-1]['size_bytes']==len(ddsraw)
        if checker:assert tex['format']=='RGBA8' and tex['width']==tex['height']==64 and len(tex['mips'])==1
        return {'positions':positions,'uvs':uvs,'indices':indices,'normals':normals,'world':world}


def source_front(data,camera,block):
    toward_eye=[-v for v in shared.camera_basis(camera)[2]];front=[];back=[];cosines=[]
    world_points=[shared.matvec(data['world'],p)[:3] for p in data['positions']]
    assert shared.world_determinant(data['world'])>0
    for start in range(0,len(data['indices']),3):
        ids=data['indices'][start:start+3];a,b,c=[data['positions'][i] for i in ids]
        normal=shared.cross(shared.subtract(b,a),shared.subtract(c,a));length=math.sqrt(shared.dot(normal,normal));assert length>0
        for i in ids:
            n=data['normals'][i];cosine=shared.dot(normal,n)/(length*math.sqrt(shared.dot(n,n)))
            assert cosine>0,'raw source cross disagrees with authored normal';cosines.append(cosine)
        a,b,c=[world_points[i] for i in ids]
        facing=shared.dot(shared.cross(shared.subtract(b,a),shared.subtract(c,a)),toward_eye)>0
        (front if facing else back).append(str(block)+':'+str(start//3))
    return {'normal_count':len(data['normals']),'triangle_count':len(data['indices'])//3,
            'cross_normal_cosine_min':min(cosines),'cross_normal_cosine_max':max(cosines),
            'front_triangle_ids':front,'back_triangle_ids':back,'renderer_front_face_metadata_used':False}


def numeric_projection(data,camera,width,height):
    right,up,forward=shared.camera_basis(camera);points=[]
    for p in data['positions']:
        world=shared.matvec(data['world'],p)[:3];d=shared.subtract(world,camera['target'])
        xy=[width/2+shared.dot(right,d)*height/camera['vertical_span'],height/2-shared.dot(up,d)*height/camera['vertical_span']]
        clip=shared.matvec(camera['view_clip_matrix'],world)
        assert_close(xy,[width*(clip[0]+1)/2,height*(1-clip[1])/2],2e-5);points.append(xy)
    return [min(p[0] for p in points),min(p[1] for p in points),max(p[0] for p in points),max(p[1] for p in points)]


def geometry_hashes(meta):return [(s['block_index'],s['vertices']['sha256'],s['indices']['sha256']) for s in meta['native_sidecars']]


def acceptance(runner,oracle):
    work=runner.work;fixture=oracle.fixture;logical=oracle.logical;initial=shared.source_hashes(fixture);checkpoints=[];report={}
    shared.save(work/'original-input-hashes.json',initial)
    def frozen(label):
        hashes=shared.source_hashes(fixture);checkpoints.append({'label':label,'hashes':hashes,'equal':hashes==initial})
        shared.save(work/'original-hash-checkpoints.json',checkpoints);assert hashes==initial,'original raw inputs changed'
    def args(root=fixture):return ['--game',oracle.game,'--root',root,'--input',logical]
    def call(label,argv,error=None,**options):
        frozen('before-'+label);stages=set(work.rglob('.bgs-scene-stage-*'))
        try:return runner.call(label,argv,error,**options)
        finally:
            frozen('after-'+label);assert set(work.rglob('.bgs-scene-stage-*'))==stages,'owned staging residue'
    def render(label,root=fixture,extra=(),error=None,**options):
        destination=work/label;data=call(label,['render-asset',*args(root),'--out',destination,*extra],error,**options)
        if error:assert not destination.exists();return data
        assert Path(data['output_directory'])==destination
        frame=destination/data['frame']['path'];assert shared.digest(frame)==data['frame']['sha256'] and frame.stat().st_size==data['frame']['size_bytes']
        frame=shared.frame_readback(destination)
        assert frame[0]['render']['mode']=='base-color-local-v1'
        for draw in frame[0]['render']['draws']:
            assert draw['sampling_policy']=='diffuse_role_srgb' and not draw['dds_header_srgb_tag_observed']
            assert draw['v_flip'] is False and not draw['alpha_blend'] and not draw['alpha_test']
        return frame
    def copy_root(label):
        root=work/(label+'-inputs');shutil.copytree(fixture,root);assert shared.source_hashes(root)==initial;return root
    # No native inspect or Python-predecoded runtime input precedes this positive.
    original=render('original');meta,raw,width,height=original
    data=oracle.check_asset(meta['asset'],fixture,original=True)
    colors={raw[at:at+3] for at in range(0,len(raw),4)}
    assert len(colors)>2,'real frame is constant apart from background'
    camera=meta['render']['camera']
    assert (width,height)==(1280,720) and camera['yaw_degrees']==35 and camera['pitch_degrees']==25
    report['original']={'raw_oracle_equal':True,'png_raw_all_pixels_equal':True,'unique_rgb':len(colors),
        'projected_bounds':numeric_projection(data,camera,width,height),
        'coverage_boundary':'No original any(RGB) mask assertion: valid black diffuse texels are retained',
        'sampling_boundary':'Original BC1 trilinear texels are not independently color-scored; causal UV/color scoring uses the owned checker'}
    inspect=call('inspect',['inspect',*args()]);assert inspect['asset']==meta['asset']
    assert not inspect['graphics_device_created'] and not inspect['native_process']['graphics_device_created']
    assert not any(Path(m['path']).name.lower()=='d3d10warp.dll' for m in inspect['native_process']['modules'])
    shared.capability_assertions(call('caps',['caps']))
    locks=['--target-x',camera['target'][0],'--target-y',camera['target'][1],'--target-z',camera['target'][2],'--span',camera['vertical_span']]
    checker=copy_root('checker');(checker/oracle.diffuse).write_bytes(shared.checker_dds())
    def positive_checker(label,root,extra):
        frame=render(label,root,extra);m,rgba,w,h=frame
        actual=oracle.check_asset(m['asset'],root,checker=True)
        chosen=m['render']['camera']
        assert chosen['target_locked'] and chosen['span_locked']
        assert_close(chosen['target'],camera['target'])
        assert math.isclose(chosen['vertical_span'],camera['vertical_span'],rel_tol=1e-6)
        if label!='camera':assert chosen['yaw_degrees']==camera['yaw_degrees'] and chosen['pitch_degrees']==camera['pitch_degrees']
        assert geometry_hashes(m)==geometry_hashes(meta),'source pos/UV/index readback changed during a material/world intervention'
        samples,projection=shared.coverage_samples(*frame)
        proof=source_front(actual,m['render']['camera'],oracle.shape['index'])
        assert projection['retained_source_front_triangles']==proof['front_triangle_ids']
        assert projection['rejected_source_back_triangles']==proof['back_triangle_ids']
        assert proof['triangle_count']==oracle.geometry['triangle_count'] and proof['normal_count']==oracle.geometry['vertex_count']
        assert all(projection['visible_triangle_sample_counts'].get(t,0)>0 for t in proof['front_triangle_ids'])
        report[label]={'projection':projection,'source_front':proof,'checker_color_samples':shared.verify_checker(samples)}
        return frame,samples,actual
    base,samples,base_data=positive_checker('checker',checker,locks)
    assert_close(base[0]['render']['camera']['view_clip_matrix'],camera['view_clip_matrix'])
    assert math.isclose(report['checker']['source_front']['cross_normal_cosine_min'],oracle.geometry['source_normal_dot_min'],abs_tol=1e-10)
    uvroot=copy_root('uv');(uvroot/oracle.diffuse).write_bytes(shared.checker_dds());nif=uvroot/logical
    payload=bytearray(nif.read_bytes());shader=field_map(oracle.shader)
    struct.pack_into('<2f',payload,shader['uvOffset']['offset'],.25,.125)
    struct.pack_into('<2f',payload,shader['uvScale']['offset'],.5,1.5);nif.write_bytes(payload)
    uv,uv_samples,_=positive_checker('uv',uvroot,locks)
    assert set(samples)==set(uv_samples)
    changes=sum(v[2]!=samples[k][2] for k,v in uv_samples.items());assert changes>30,'shader UV intervention did not change enough explained samples'
    report['uv']['changed_samples']=changes
    transformed=copy_root('transform');(transformed/oracle.diffuse).write_bytes(shared.checker_dds());nif=transformed/logical
    payload=bytearray(nif.read_bytes());node=field_map(oracle.node);angle=math.radians(12)
    rotation=[math.cos(angle),-math.sin(angle),0,math.sin(angle),math.cos(angle),0,0,0,1];span=camera['vertical_span']
    struct.pack_into('<3f',payload,node['translation']['offset'],span*.09,0,span*.04)
    struct.pack_into('<9f',payload,node['rotation']['offset'],*rotation)
    struct.pack_into('<f',payload,node['scale']['offset'],.8);nif.write_bytes(payload)
    transformed_frame,_,transformed_data=positive_checker('transform',transformed,locks)
    assert transformed_data['world']!=base_data['world']
    assert report['transform']['projection']['projected_bounds']!=report['checker']['projection']['projected_bounds']
    other,_,_=positive_checker('camera',checker,[*locks,'--yaw-deg',70,'--pitch-deg',15])
    assert other[0]['render']['camera']['yaw_degrees']==70 and other[0]['render']['camera']['pitch_degrees']==15
    assert other[0]['render']['camera']['view_clip_matrix']!=camera['view_clip_matrix'] and other[1]!=base[1]
    report['camera']['input_policy']='same owned positive checker, only camera changes'
    # Classic-specific corruption. Counts with absent declared payload are
    # malformed, not evidence for a well-formed unsupported effect/particle.
    for index,path in enumerate((logical,oracle.diffuse)):
        root=copy_root('missing-'+str(index));(root/path).unlink()
        render('missing-'+str(index),root,error='missing_asset')
    shape=field_map(oracle.shape);texture=field_map(oracle.texset)
    def patched(field,fmt,value):
        result=bytearray(oracle.raw);struct.pack_into('<'+fmt,result,field['offset'],value);return result
    def empty_diffuse():
        prefix=texture['texture[0].length']['offset'];end=texture['texture[0]']['end']
        result=bytearray(oracle.raw[:prefix]+struct.pack('<I',0)+oracle.raw[end:])
        size_at=oracle.header['blockSizes']['offset']+4*oracle.texset['index']
        struct.pack_into('<I',result,size_at,oracle.texset['length']-texture['texture[0]']['length'])
        return result
    cases=[('truncate-header',oracle.raw[:oracle.fields['header']['end']-1],'malformed_input'),
        ('truncate-block',oracle.raw[:oracle.shader['end']-1],'malformed_input'),
        ('truncate-geometry',oracle.raw[:oracle.fields['descriptor']['index_start']-1],'malformed_input'),
        ('bad-index',patched(shape['triangleIndices'],'H',oracle.geometry['vertex_count']),'malformed_input'),
        ('wrong-bs',patched(oracle.header['bsVersion'],'I',130),'unsupported_format'),
        ('shader-ref-invalid',patched(shape['shaderRef'],'I',len(oracle.blocks)),'malformed_input'),
        ('shader-ref-type',patched(shape['shaderRef'],'I',oracle.node['index']),'unsupported_feature'),
        ('texset-ref-invalid',patched(shader['textureSetRef'],'I',len(oracle.blocks)),'malformed_input'),
        ('texset-ref-type',patched(shader['textureSetRef'],'I',oracle.node['index']),'malformed_input'),
        ('empty-diffuse',empty_diffuse(),'missing_asset'),
        ('unsupported-shader-subtype',patched(shader['shaderType'],'I',99),'unsupported_feature'),
        ('unsupported-alpha',patched(shader['alpha'],'f',.5),'unsupported_feature'),
        ('unsupported-alpha-property',patched(shape['alphaRef'],'I',oracle.shader['index']),'unsupported_feature'),
        ('unsupported-skin',patched(shape['skinInstanceRef'],'I',oracle.shader['index']),'unsupported_feature'),
        ('unsupported-controller',patched(shape['controller'],'I',oracle.shader['index']),'unsupported_feature'),
        ('effects-missing-payload',patched(node['numEffects'],'I',1),'malformed_input'),
        ('particle-missing-payload',patched(shape['particleDataSize'],'I',1),'malformed_input')]
    for label,payload,error in cases:
        root=copy_root(label);(root/logical).write_bytes(payload);render(label,root,error=error)
    for label,edit,error in [('dds-truncated',lambda d:d[:-1],'malformed_input'),
                            ('dds-format',lambda d:d[:84]+b'FAIL'+d[88:],'unsupported_format')]:
        root=copy_root(label);p=root/oracle.diffuse;p.write_bytes(edit(p.read_bytes()));render(label,root,error=error)
    for game in ('skyrim-le','starfield'):
        call('unsupported-'+game,['inspect','--game',game,'--root',fixture,'--input',logical],'unsupported_game')
    call('unsafe-logical',['inspect','--game',oracle.game,'--root',fixture,'--input','../escape.nif'],'unsafe_path')
    # All unsafe output targets use an OWNED source copy, never the frozen input.
    protected=work/'protected';protected.mkdir();protected_root=protected/'source';shutil.copytree(fixture,protected_root)
    protected_hashes=shared.source_hashes(protected_root)
    existing=work/'existing';existing.mkdir();sentinel=existing/'sentinel';sentinel.write_bytes(b'unchanged')
    for label,destination,error in [('out-existing',existing,'output_exists'),('out-root',protected_root,'unsafe_path'),
        ('out-inside',protected_root/'new-result','unsafe_path'),('out-ancestor',protected,'unsafe_path'),
        ('out-input',protected_root/logical,'unsafe_path')]:
        call(label,['render-asset',*args(protected_root),'--out',destination],error)
        assert sentinel.read_bytes()==b'unchanged' and shared.source_hashes(protected_root)==protected_hashes
    moved=work/'relocated-原生-é';moved.mkdir();exe=moved/'bgs-scene.exe';shutil.copyfile(runner.exe,exe)
    clean={k:v for k,v in runner.env.items() if k.upper() not in ('PYTHONPATH','PYTHONHOME','VIRTUAL_ENV','CONDA_PREFIX')}
    clean['PATH']=str(Path(os.environ['SystemRoot'])/'System32')
    relocated=render('relocated-frame',exe=exe,env=clean)
    oracle.check_asset(relocated[0]['asset'],fixture,original=True)
    assert relocated[0]['native_process']['image']==str(exe) and shared.digest(exe)==shared.digest(runner.exe)
    assert_close(relocated[0]['render']['camera']['view_clip_matrix'],camera['view_clip_matrix'])
    assert list(moved.iterdir())==[exe]
    report['relocation']={'exe_only':True,'clean_path':clean['PATH'],'image_sha256':shared.digest(exe)}
    report['original_hashes_unchanged']=True
    assert all(c['job_active_process_zero_observed'] for c in runner.records)
    return report


def main():
    p=argparse.ArgumentParser();p.add_argument('--exe',type=Path,required=True);p.add_argument('--work-root',type=Path,required=True)
    p.add_argument('--fixture',type=Path,required=True);p.add_argument('--input',required=True);p.add_argument('--oracle-root',type=Path,required=True)
    p.add_argument('--game',default='skyrim-se-classic',choices=['skyrim-se-classic','skyrim-ng'])
    a=p.parse_args()
    if os.name!='nt':raise RuntimeError('Windows required before filesystem side effects')
    root=a.work_root.resolve(strict=True);fixture=a.fixture.resolve(strict=True)
    assert root.is_dir() and root!=Path(root.anchor) and not (root.is_relative_to(fixture) or fixture.is_relative_to(root))
    work=root/('classic-'+uuid.uuid4().hex);work.mkdir();before=sorted(x.name for x in Path(root.anchor).iterdir())
    shared.save(work/'drive-root-before.json',before);result={'ok':False,'work':str(work)}
    try:
        oracle=ClassicOracle(fixture,a.input,a.oracle_root.resolve(strict=True),game=a.game)
        runner=shared.Runner(work,a.exe.resolve(strict=True));result['checks']=acceptance(runner,oracle);result['ok']=True
    except Exception as error:result.update(error=str(error),traceback=traceback.format_exc())
    finally:
        after=sorted(x.name for x in Path(root.anchor).iterdir());result['drive_root_unchanged']=before==after
        shared.save(work/'drive-root-after.json',after)
        if before!=after:result['ok']=False
        shared.save(work/'verification.json',result);print(json.dumps(result,ensure_ascii=False))
    return 0 if result['ok'] else 1


if __name__=='__main__':raise SystemExit(main())
