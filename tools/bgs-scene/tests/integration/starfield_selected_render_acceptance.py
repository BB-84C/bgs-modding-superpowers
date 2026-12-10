"""Raw selected Starfield geometry/BC1 checker acceptance, not a full shader.

Only explicit raw paths reach the native CLI. The caller supplies project-authored
research reader paths as TEST oracles; they are loaded after the first native
inspection returns and are never installed, executed as third-party programs, or
used to supply predecoded runtime data. CDB stays external and is never copied.
"""
import argparse
import hashlib
import importlib.util
import json
import math
import os
from pathlib import Path, PureWindowsPath
import shutil
import struct
import traceback
import uuid

import cli_acceptance as shared
import starfield_inspection_acceptance as inspection

EXPRESSION='checked-reference-base-map-v1'
SCOPE='selected-geometry-only'
IDENTITY=[1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1]
CHECKER_RGB=((255,0,0),(0,255,0),(0,0,255),(255,255,0))


def read(path):return json.loads(Path(path).read_text(encoding='utf-8'))
def f32(value):return struct.unpack('<f',struct.pack('<f',value))[0]
def multiply(a,b):return [sum(a[4*r+k]*b[4*k+c] for k in range(4)) for r in range(4) for c in range(4)]
def close(a,b,tolerance=2e-5):
    assert len(a)==len(b) and all(math.isclose(x,y,abs_tol=tolerance,rel_tol=tolerance) for x,y in zip(a,b)), 'numeric source mismatch'


def logical(value):
    value=value.replace('\\','/').lower()
    assert value and not PureWindowsPath(value).drive and not value.startswith('/') and ':' not in value
    assert all(p not in ('','.','..') for p in value.split('/')), 'unsafe oracle logical path'
    return value


def full_path(value,prefix,extension):
    value=value.replace('\\','/').lower();parts=value.split('/')
    if prefix.rstrip('/') in parts:value='/'.join(parts[parts.index(prefix.rstrip('/')):])
    else:value=prefix+value
    return logical(value.rsplit('.',1)[0]+extension if '.' in value.rsplit('/',1)[-1] else value+extension)


def load_reader(path,name):
    path=Path(path).resolve(strict=True);assert path.is_file() and path.suffix=='.py'
    spec=importlib.util.spec_from_file_location(name,path);module=importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module);return module


def matrix_from_raw(values):
    assert len(values)==13 and all(math.isfinite(v) for v in values)
    return [
        values[3]*values[12],values[4]*values[12],values[5]*values[12],values[0],
        values[6]*values[12],values[7]*values[12],values[8]*values[12],values[1],
        values[9]*values[12],values[10]*values[12],values[11]*values[12],values[2],0,0,0,1]


def verify_scope(asset,block,slot):
    assert asset['game']=='starfield' and asset['surface_count']==len(asset['surfaces'])==1
    assert not asset['unsupported_features'] and asset['unconsumed_features']
    metadata=asset['metadata']
    for value in (metadata,asset['surfaces'][0]['metadata']):
        assert value['preview_expression']==EXPRESSION and value['scene_scope']==SCOPE and value['whole_weapon_claim'] is False
    binding=metadata['binding'];assert binding['geometry_block']==block and binding['mesh_slot']==slot
    assert binding['static_lighting_property'] is True and asset['surfaces'][0]['block_index']==block
    assert binding['metadata']['unselected_draws'] and block not in binding['metadata']['unselected_draws']
    assert len(binding['mesh_slots'])==4 and binding['mesh_slots'][slot]['present'] is True
    return binding


def verify_numeric(surface,expected):
    assert surface['positions']==expected['positions'], 'raw position projection mismatch'
    assert surface['uvs']==expected['uvs'], 'raw half UV mismatch'
    assert surface['indices']==expected['indices'], 'raw index/winding mismatch'
    assert surface['vertex_count']==len(expected['positions']) and surface['triangle_count']==len(expected['indices'])//3
    close(surface['world_matrix'],expected['world'])


def source_front(data,camera,two_sided=False):
    """Authored 10:10:10 normal/cross agreement, with degenerates kept in arrays."""
    assert shared.world_determinant(data['world'])>0
    world=[shared.matvec(data['world'],p)[:3] for p in data['positions']]
    eye=[-v for v in shared.camera_basis(camera)[2]];front=[];back=[];degenerate=[];cosines=[]
    for at in range(0,len(data['indices']),3):
        ids=data['indices'][at:at+3];a,b,c=[data['positions'][i] for i in ids]
        normal=shared.cross(shared.subtract(b,a),shared.subtract(c,a));length=math.sqrt(shared.dot(normal,normal))
        # Collinearity is defined on actual quantized source positions. Casting
        # q/32767 to f32 can turn an exactly collinear source triple into a tiny
        # numerical sliver; that is not an authored front/normal contradiction.
        qa,qb,qc=[data.get('positions_q',data['positions'])[i] for i in ids]
        exact_cross=shared.cross(shared.subtract(qb,qa),shared.subtract(qc,qa))
        if shared.dot(exact_cross,exact_cross)==0:degenerate.append(at//3);continue
        assert length>0, 'nondegenerate source collapsed in native f32 projection'
        authored=[sum(data['normals'][i][k] for i in ids) for k in range(3)]
        nl=math.sqrt(shared.dot(authored,authored));assert nl>0, 'nondegenerate triangle lacks authored normal'
        cosine=shared.dot(normal,authored)/(length*nl)
        assert cosine>0, ('source index cross disagrees with packed normal',at//3,cosine)
        cosines.append(cosine);a,b,c=[world[i] for i in ids]
        (front if shared.dot(shared.cross(shared.subtract(b,a),shared.subtract(c,a)),eye)>0 else back).append(at//3)
    assert front and cosines
    return {'front':front,'back':back,'degenerate':degenerate,'cross_normal_cosine_min':min(cosines),
            'triangles':len(data['indices'])//3,'two_sided':two_sided,'renderer_winding_metadata_used':False}


def project(data,camera,width,height):
    assert camera.get('projection','orthographic')=='orthographic' and camera['vertical_span']>0
    right,up,forward=shared.camera_basis(camera);result=[]
    for position in data['positions']:
        p=shared.matvec(data['world'],position)[:3];d=shared.subtract(p,camera['target']);factor=height/camera['vertical_span']
        result.append([width/2+shared.dot(right,d)*factor,height/2-shared.dot(up,d)*factor,shared.dot(forward,d)])
        if 'view_clip_matrix' in camera:
            clip=shared.matvec(camera['view_clip_matrix'],p)
            close(result[-1][:2],[width*(clip[0]+1)/2,height*(1-clip[1])/2],.002)
    return result


def samples(data,camera,width,height,material,texture_size=64,step=4):
    """Triangle-bbox sample grid, source-normal culling and independent depth.

    No dense reference renderer: only finite pixel-center candidates, affine
    orthographic interpolation and first-channel UV are evaluated. Near edges
    on either side are excluded, including occluded edges, to avoid raster ties.
    """
    proof=source_front(data,camera,material['two_sided']);points=project(data,camera,width,height)
    admitted=set(proof['front']+(proof['back'] if material['two_sided'] else []));hits={};boundaries=set();gradients={}
    uv=[[v[i]*material['uv_scale'][i]+material['uv_offset'][i] for i in range(2)] for v in data['uvs']]
    for triangle in sorted(admitted):
        ids=data['indices'][triangle*3:triangle*3+3];xyz=[points[i] for i in ids];tex=[uv[i] for i in ids]
        (ax,ay,az),(bx,by,bz),(cx,cy,cz)=xyz;den=(by-cy)*(ax-cx)+(cx-bx)*(ay-cy)
        if abs(den)<1e-10:continue
        dx=[((tex[1][k]-tex[0][k])*(cy-ay)-(tex[2][k]-tex[0][k])*(by-ay))/den for k in range(2)]
        dy=[((bx-ax)*(tex[2][k]-tex[0][k])-(cx-ax)*(tex[1][k]-tex[0][k]))/den for k in range(2)]
        rho=max(math.hypot(*dx),math.hypot(*dy))*texture_size
        gradients[triangle]={'dUVdx':dx,'dUVdy':dy,'footprint_texels':rho}
        lo_x=max(0,int(min(p[0] for p in xyz)-3));hi_x=min(width-1,math.ceil(max(p[0] for p in xyz)+3))
        lo_y=max(0,int(min(p[1] for p in xyz)-3));hi_y=min(height-1,math.ceil(max(p[1] for p in xyz)+3))
        for y in range(2+max(0,math.ceil((lo_y-2)/step))*step,hi_y+1,step):
            for x in range(2+max(0,math.ceil((lo_x-2)/step))*step,hi_x+1,step):
                a=((by-cy)*(x+.5-cx)+(cx-bx)*(y+.5-cy))/den
                b=((cy-ay)*(x+.5-cx)+(ax-cx)*(y+.5-cy))/den;c=1-a-b
                distance=min(weight*abs(den)/math.hypot(v[0]-u[0],v[1]-u[1]) for weight,u,v in
                    ((a,(bx,by),(cx,cy)),(b,(cx,cy),(ax,ay)),(c,(ax,ay),(bx,by))))
                key=(x,y)
                if -2<distance<2:boundaries.add(key)
                if min(a,b,c)<0:continue
                depth=a*az+b*bz+c*cz
                if key not in hits or depth<=hits[key]['depth']:
                    hits[key]={'x':x,'y':y,'depth':depth,'triangle':triangle,'edge_pixels':distance,
                               'uv':[a*tex[0][i]+b*tex[1][i]+c*tex[2][i] for i in range(2)],'rho':rho}
    hits={k:v for k,v in hits.items() if k not in boundaries}
    outside=[(x,y) for y in range(2,height,step) for x in range(2,width,step) if (x,y) not in hits and (x,y) not in boundaries]
    assert len(hits)>100, 'insufficient independently projected interior samples'
    proof.update(sample_count=len(hits),grid_step=step,gradients=gradients,
                 projected_bounds=[min(p[0] for p in points),min(p[1] for p in points),max(p[0] for p in points),max(p[1] for p in points)])
    return hits,outside,proof


def checker_dds(size=64):
    assert size>=16 and size%8==0
    header=bytearray(148);header[:4]=b'DDS '
    for at,value in {4:124,8:0x81007,12:size,16:size,20:size*size//2,24:0,28:1,76:32,80:4,
                     108:0x1000,128:72,132:3,140:1}.items():struct.pack_into('<I',header,at,value)
    header[84:88]=b'DX10';colors=(0xf800,0x07e0,0x001f,0xffe0)
    return bytes(header)+b''.join(struct.pack('<HHI',colors[(2 if y>=size//8 else 0)+(1 if x>=size//8 else 0)],0,0)
        for y in range(size//4) for x in range(size//4))


def verify_checker(raw,width,hits,outside,material,size=64):
    for x,y in outside:
        at=(y*width+x)*4;assert raw[at:at+3]==b'\0\0\0', ('coverage outside source silhouette',x,y)
    count=0;rows=[];colors=set()
    for (x,y),sample in hits.items():
        at=(y*width+x)*4;rgb=list(raw[at:at+3]);assert any(rgb), ('checker hole',x,y)
        uv=[value%1 if material['wrap_u' if i==0 else 'wrap_v'] else min(max(value,0),1-1e-10)
            for i,value in enumerate(sample['uv'])]
        margin=(2+sample['rho'])/size
        if sample['rho']>4 or any(min(abs(z-edge) for edge in (0,.5,1))<=margin for z in uv):continue
        expected=CHECKER_RGB[(2 if uv[1]>=.5 else 0)+(1 if uv[0]>=.5 else 0)]
        assert max(abs(a-b) for a,b in zip(rgb,expected))<=2, ('filtered constant-patch checker RGB',sample,rgb,expected)
        count+=1;colors.add(expected);rows.append(dict(sample,expected_rgb=expected,actual_rgb=rgb))
    assert count>30 and len(colors)>=2, ('insufficient color/UV discrimination',count,len(colors))
    return {'checked_samples':count,'colors':len(colors),'samples':rows,
            'filter_scope':'one-mip BC1-sRGB checker, constant patches; bilinear seam margin 2+rho texels; rho<=4; RGB tolerance 2'}


def check_dx10(raw,texture):
    assert len(raw)>=148 and raw[:4]==b'DDS ' and raw[84:88]==b'DX10'
    fmt,dimension,misc,array,alpha=struct.unpack_from('<5I',raw,128)
    assert (fmt,dimension,misc,array)==(72,3,0,1) and alpha in (0,1,3)
    width,height,count=struct.unpack_from('<I',raw,16)[0],struct.unpack_from('<I',raw,12)[0],struct.unpack_from('<I',raw,28)[0]
    assert (texture['width'],texture['height'],texture['header_bytes'],texture['dxgi_format'],texture['srgb_tagged'])==(width,height,148,72,True)
    assert texture['format']=='BC1' and texture['raw_header_hex']==raw[:148].hex() and len(texture['mips'])==count
    at=148;levels=[]
    for mip in texture['mips']:
        pitch=max(1,(width+3)//4)*8;size=pitch*max(1,(height+3)//4)
        assert (mip['source_offset'],mip['row_pitch'],mip['size_bytes'],mip['width'],mip['height'])==(at,pitch,size,width,height)
        levels.append({'offset':at,'bytes':size,'sha256':hashlib.sha256(raw[at:at+size]).hexdigest()})
        at+=size;width=max(1,width//2);height=max(1,height//2)
    assert at==len(raw)
    return levels


class RawOracle:
    def __init__(self,fixture,logical_nif,cdb,block,slot,oracle_root,mesh_reader,material_oracle):
        self.fixture=fixture.resolve(strict=True);self.logical=logical(logical_nif);self.cdb=cdb.resolve(strict=True)
        self.block=block;self.slot=slot;assert 0<=slot<4
        self.reader=load_reader(oracle_root/'reader.py','selected_scene_test_reader')
        self.mesh_reader=load_reader(mesh_reader,'selected_mesh_test_reader')
        self.binding_reader=self.reader.load_helper('selected_prefix_test_reader','bgs-scene-phase2/mf2-starfield-material/decoder/nif_binding.py')
        self.qualification=read(oracle_root/'geometry-readiness.json');self.material_oracle=read(material_oracle)
        self.material_sha=inspection.digest(self.cdb)
        assert self.material_sha==self.material_oracle['mf3_summary']['cdb']['sha256']
        assert inspection.digest(Path(self.material_oracle['source_file']))==self.material_oracle['source_sha256']
        objects={o['db_id']:o for o in self.material_oracle['objects']};self.objects=objects
        root=objects[self.material_oracle['mf3_summary']['target']]
        def component(obj,name,slot=0):return next(c['fields'] for c in obj['components'] if c['class_name']==name and c['slot']==slot)
        layer=objects[component(root,'BSMaterial::LayerID')['ID']]
        material=objects[component(layer,'BSMaterial::MaterialID')['ID']]
        texture=objects[component(material,'BSMaterial::TextureSetID')['ID']]
        self.diffuse=full_path(component(texture,'BSMaterial::MRTextureFile')['FileName'],'textures/','.dds')
        self.root_material=root
        self.material_ids={'first_layer_db_id':layer['db_id'],'material_db_id':material['db_id'],
                           'texture_set_db_id':texture['db_id'],'uv_stream_db_id':component(layer,'BSMaterial::UVStreamID')['ID']}
        self.blender_id=component(root,'BSMaterial::BlenderID')['ID']
        assert component(objects[self.blender_id],'BSMaterial::ParamBool')['Value'] is False
        self.initial=shared.source_hashes(self.fixture);assert len(self.initial)==3 and not self.cdb.is_relative_to(self.fixture)
        value=self.values(self.fixture);self.mesh=value['mesh_logical']
        expected={row['sha256'] for row in self.qualification['inputs'].values()}
        assert inspection.digest(self.fixture/self.logical) in expected and inspection.digest(self.fixture/self.mesh) in expected
        assert set(self.initial)=={self.logical,self.mesh,self.diffuse}
        assert value['path']==self.qualification['nif']['parent_path']['paths'][0]
        assert len(value['indices'])//3==1751 and len(value['positions'])==2083
        self.helper_sources={str(p):inspection.digest(p) for p in (oracle_root/'reader.py',mesh_reader,material_oracle,Path(self.binding_reader.__file__))}

    def expected_material(self):
        # Reference name index21 mask excludes TwoSided, then root ParamBool[0]
        # writes in component insertion order. Never use Blender bool[0] here.
        two_sided=False
        for component in self.root_material['components']:
            if component['class_name']=='BSMaterial::ShaderModelComponent':
                assert component['fields']['FileName']=='2LayerStandard';two_sided=False
            if component['class_name']=='BSMaterial::ParamBool' and component['slot']==0:
                value=component['fields']['Value']
                if value is not None:assert isinstance(value,bool);two_sided=value
        return {'uv_scale':[1,1],'uv_offset':[0,0],'wrap_u':True,'wrap_v':True,'two_sided':two_sided}

    def values(self,root):
        raw=(root/self.logical).read_bytes();scene=self.reader.parse_scene(raw,selected=self.block)
        assert scene['parent_path']['status']=='unique';path=scene['parent_path']['paths'][0]
        selected=scene['nodes'][self.block];slot=selected['slots'][self.slot];assert slot['presence']['values']==[1]
        mesh_logical=full_path(slot['mesh_name']['value'],'geometries/','.mesh')
        packed=(root/mesh_logical).read_bytes();mesh=self.mesh_reader.parse(packed)
        assert self.mesh_reader.repack(mesh)==packed and slot['vertex_count']==mesh['vertex_count'] and slot['index_count']==mesh['index_count']
        points=[[f32(q/32767*mesh['scale']) for q in row] for row in mesh['positions']]
        uv=[list(row) for row in self.mesh_reader.decode_uv(mesh['uv1'])]
        normals=[[f32(((word>>shift)&1023)/511.5-1) for shift in (0,10,20)] for word in mesh['normals']]
        world=IDENTITY[:]
        for index in path:world=multiply(world,matrix_from_raw(scene['nodes'][index]['raw13']['values']))
        base=self.binding_reader.parse_nif(raw);binding=next(b for b in base['bindings'] if b['geometry_block']==self.block)
        material=full_path(binding['raw_material_name'],'materials/','.mat')
        assert selected['shader']==self.qualification['selected']['shader'] and material==logical(self.qualification['selected']['material'])
        assert scene['header']['version']['bs']==173 and selected['controller']==selected['skin']==selected['alpha']==0xffffffff
        assert not selected['flags']&0x201 and binding['shader']['controller']==0xffffffff
        assert binding['shader']['early_return'] and binding['shader']['name']
        assert all(scene['nodes'][i]['controller']==0xffffffff and not scene['nodes'][i]['flags']&1 for i in path)
        return {'positions':points,'positions_q':mesh['positions'],'uvs':uv,'indices':mesh['indices'],'normals':normals,'world':world,'path':path,
                'scene':scene,'selected':selected,'slot':slot,'raw':raw,'mesh_raw':packed,'mesh':mesh,
                'mesh_logical':mesh_logical,'binding':binding,'material':material}

    def check(self,asset,root,original=False):
        binding=verify_scope(asset,self.block,self.slot);expected=self.values(root);surface=asset['surfaces'][0]
        verify_numeric(surface,expected)
        assert asset['vertex_count']==len(expected['positions']) and asset['triangle_count']==len(expected['indices'])//3
        assert binding['metadata']['parent_path']==expected['path'] and binding['shader_block']==expected['selected']['shader']
        close(binding['nif_root_transform'],expected['world'])
        assert binding['logical_material']==expected['material'] and binding['source']==asset['nif']
        assert binding['metadata']['header']['block_count']==expected['scene']['header']['block_count']
        assert binding['metadata']['selected']['transform_offset']==expected['selected']['raw13']['offset']
        assert len(binding['metadata']['path_nodes'])==len(expected['path'])-1
        for got,index in zip(binding['metadata']['path_nodes'],expected['path'][:-1]):
            node=expected['scene']['nodes'][index];assert got['index']==index and got['name']==node['name'] and got['children']==node['children']
            assert got['transform']==node['raw13']['values'];close(got['matrix'],matrix_from_raw(node['raw13']['values']))
        assert binding['metadata']['unselected_draws']==[b['index'] for b in expected['scene']['block_table'] if b['type']=='BSGeometry' and b['index']!=self.block]
        for got,want in zip(binding['mesh_slots'],expected['selected']['slots']):
            assert got['present']==bool(want['presence']['values'][0])
            if got['present']:assert (got['vertex_count'],got['index_count'],got['mesh_flags'],got['logical_mesh'])==(
                want['vertex_count'],want['index_count'],want['mesh_flags'],full_path(want['mesh_name']['value'],'geometries/','.mesh'))
        sources=asset['required_files'];assert len(sources)==4
        expected_paths=[root/self.logical,root/expected['mesh_logical'],self.cdb,root/self.diffuse]
        for got,path in zip(sources,expected_paths):
            assert Path(got['physical_path']).resolve()==path.resolve() and got['sha256']==inspection.digest(path) and got['size']==path.stat().st_size
        material=surface['material'];assert material['source']==sources[2] and material['diffuse_logical']==self.diffuse
        assert material['root_template']==EXPRESSION and material['uv_scale']==[1,1] and material['uv_offset']==[0,0]
        assert material['wrap_u'] and material['wrap_v'] and material['alpha']==1
        assert material['two_sided']==self.expected_material()['two_sided']
        assert not material['alpha_blend'] and not material['alpha_test'] and material['z_write'] and material['z_test']
        proof=asset['metadata']['base_map_projection'];assert proof==surface['metadata']['base_map_projection']
        assert proof['source_sha256']==self.material_sha and proof['logical_material']==expected['material']
        assert proof['target_db_id']==self.material_oracle['mf3_summary']['target'] and proof['diffuse_binding_verified']
        assert all(proof[k]==v for k,v in self.material_ids.items())
        assert proof['layer_mask']==3 and proof['continuous_layer_count']==2 and proof['shader_model_name']=='2LayerStandard' and proof['shader_model']==21
        assert not proof['whole_weapon_claim'] and not proof['full_shader'] and not proof['lighting_or_pbr_evaluated']
        assert proof['scene_scope']==SCOPE and not proof['translucent'] and not proof['effective_has_opacity']
        assert proof['effective_alpha_threshold']==0 and proof['effective_color_flags']==1
        assert proof['effective_two_sided']==material['two_sided']
        assert proof['guards'] and all(g['passed'] is True and g['guard'] for g in proof['guards'])
        assert proof['typed_links'] and proof['unconsumed_components'] and proof['unconsumed_event_ranges']
        assert len(proof['unconsumed_layers'])==1 and proof['unconsumed_layers'][0]['layer_slot']==1
        assert proof['unconsumed_layers'][0]['blend_color'] is False and proof['unconsumed_layers'][0]['raw_event_inventory']
        assert proof['unconsumed_layers'][0]['blender_db_id']==self.blender_id
        assert all(d['authority'] and d['raw_input_state'] and d['reference_source'] for d in proof['decisions'])
        for name in ('Layer0.tint','Layer0.uv.scale','Layer0.uv.offset'):
            rows=[d for d in proof['decisions'] if d['decision']==name]
            assert rows and any(d['raw_input_state'].startswith('raw-null') and 'reference-constructor' in d['authority'] for d in rows)
        assert proof['root_component_consumption_order'] and proof['depth_authority'] and proof['bound_diffuse_source']==sources[3]
        assert [(v['class_name'],v['slot']) for v in proof['root_component_consumption_order']]==[
            (v['class_name'],v['slot']) for v in self.root_material['components']]
        assert material['metadata']['diffuse_binding_verified'] and material['metadata']['bound_diffuse_source']==sources[3]
        texture=surface['diffuse'];assert texture['source']==sources[3]
        levels=check_dx10((root/self.diffuse).read_bytes(),texture)
        if original:assert len(levels)==11 and (texture['width'],texture['height'])==(1024,1024)
        meshmeta=surface['metadata']['external_mesh']
        assert meshmeta['positions_quantized']==[list(p) for p in expected['mesh']['positions']]
        assert meshmeta['uv1_half_bits']==[list(p) for p in expected['mesh']['uv1']]
        assert meshmeta['normals_packed_u32']==expected['mesh']['normals']
        assert meshmeta['attribute_counts']['uv2']==meshmeta['attribute_counts']['colors']==meshmeta['attribute_counts']['weights']==0
        assert surface['metadata']['typed_mesh_context']=={'vertex_count':len(expected['positions']),
            'uv1_count':len(expected['uvs']),'uv2_count':0,'color_count':0,'static_lighting_property':True}
        return expected


def output_preflight(work):
    # Same OwnedOutput sibling-stage naming as src/core/filesystem.cpp. Selection
    # guarantees one surface, so the actual sidecar index is 0, never a guess.
    longest=work/('.bgs-scene-stage-'+'0'*32)/'surface-0.vertices.f32le'
    count=len(str(longest).encode('utf-16-le'))//2
    if count>239:raise ValueError('selected acceptance output staging exceeds 239 UTF-16 units before mkdir: '+str(count))
    return {'maximum_stage_utf16_units':count,'limit':239,'longest':str(longest)}


def camera_arguments(camera,*,yaw=None,pitch=None):
    """Lock target/span and choose each angle once; never append overrides."""
    return ['--target-x',camera['target'][0],'--target-y',camera['target'][1],'--target-z',camera['target'][2],
            '--span',camera['vertical_span'],'--yaw-deg',camera['yaw_degrees'] if yaw is None else yaw,
            '--pitch-deg',camera['pitch_degrees'] if pitch is None else pitch]


def render_argv(binding_arguments,out,extra=()):
    """The actual nested render -> guarded call -> Runner argument seam."""
    return ['render-geometry',*binding_arguments,'--out',out,*extra]


def acceptance(runner,a):
    work=runner.work;fixture=a.fixture;cdb=a.cdb;checkpoints=[];initial=shared.source_hashes(fixture);cdb_sha=inspection.digest(cdb)
    assert len(initial)==3 and not cdb.is_relative_to(fixture)
    source_files={str(fixture/p):h for p,h in initial.items()};source_files[str(cdb)]=cdb_sha
    shared.save(work/'original-input-hashes.json',source_files)
    def frozen(label):
        current={str(fixture/p):h for p,h in shared.source_hashes(fixture).items()};current[str(cdb)]=inspection.digest(cdb)
        checkpoints.append({'label':label,'hashes':current,'equal':current==source_files})
        shared.save(work/'input-checkpoints.json',checkpoints);assert current==source_files, 'original resource changed'
    def args(root=fixture,block=None,slot=None,cdb_path=cdb):
        return ['--game','starfield','--root',root,'--input',a.input,'--cdb',cdb_path,
                '--geometry-block',a.geometry_block if block is None else block,'--mesh-slot',a.mesh_slot if slot is None else slot]
    def call(label,argv,error=None,**kw):
        frozen('before-'+label);stages=set(work.rglob('.bgs-scene-stage-*'));old=shared.source_hashes(work/'o') if (work/'o').exists() else None
        parent_entries=sorted(p.name for p in cdb.parent.iterdir())
        try:
            value=runner.call(label,argv,error,**kw)
            doc=read(work/(label+'.stdout.json'));assert doc['command']==('capabilities' if argv[0]=='caps' else argv[0])
            return value
        finally:
            frozen('after-'+label);assert stages==set(work.rglob('.bgs-scene-stage-*')), 'staging residue'
            assert sorted(p.name for p in cdb.parent.iterdir())==parent_entries, 'CDB parent side effect'
            if old is not None:assert shared.source_hashes(work/'o')==old, 'old frame modified'
    inspected=call('i',['inspect-geometry',*args()]);inspection.cpu_audit(inspected,runner.exe)
    assert inspected['scene_scope']==SCOPE and inspected['preview_expression']==EXPRESSION and inspected['whole_weapon_claim'] is False
    # Runtime has returned before TEST-only helper/oracle import and decoding.
    oracle=RawOracle(fixture,a.input,cdb,a.geometry_block,a.mesh_slot,a.oracle_root,a.mesh_reader,a.material_oracle)
    source=oracle.check(inspected['asset'],fixture,original=True)
    inspection.roster(call('caps',['caps']))
    def render(label,root=fixture,extra=(),error=None,destination=None,**kw):
        out=work/label if destination is None else destination
        value=call(label,render_argv(args(root),out,extra),error,**kw)
        if error:
            if destination is None:assert not out.exists()
            return value
        assert Path(value['output_directory'])==out
        assert shared.digest(out/value['frame']['path'])==value['frame']['sha256']
        frame=shared.frame_readback(out);m,raw,w,h=frame
        assert m['scene_scope']==SCOPE and m['preview_expression']==EXPRESSION and m['whole_weapon_claim'] is False
        assert (w,h)==(1280,720) and m['render']['mode']=='base-color-local-v1'
        system=Path(os.environ['SystemRoot']).resolve()
        for module in m['native_process']['modules']:
            p=Path(module['path']).resolve();assert p==Path(m['native_process']['image']).resolve() or p.is_relative_to(system)
        for draw in m['render']['draws']:
            assert draw['sampler_filter']=='MIN_MAG_MIP_LINEAR' and draw['sampling_policy']=='diffuse_role_srgb'
            assert draw['dds_header_srgb_tag_observed'] and draw['v_flip'] is False
        return frame
    original=render('o');meta,raw,w,h=original
    assert meta['asset']==inspected['asset'];camera=meta['render']['camera'];material=meta['asset']['surfaces'][0]['material']
    original_colors=len({raw[i:i+3] for i in range(0,len(raw),4)})
    assert original_colors>2, 'qualified real base-map frame is constant apart from background'
    front=source_front(source,camera,material['two_sided']);assert len(front['degenerate'])==5
    original_samples,_,original_projection=samples(source,camera,w,h,material)
    shared.save(work/'original-numeric.json',{'source_front':front,'projection':original_projection,
        'source_numeric':{k:source[k] for k in ('positions','positions_q','uvs','indices','normals','world','path')}})
    report={'original':{'source_front':front,'projection_evidence':'original-numeric.json','black_texels_are_not_holes':True,
                        'unique_rgb':original_colors,
                        'pixel_boundary':'original filtered DDS is not scored with nearest mip0 probes'},'fixture_sha256':initial}
    locks=camera_arguments(camera)
    def owned(label):
        root=work/('r'+label);assert not root.exists();shutil.copytree(fixture,root);assert shared.source_hashes(root)==initial;return root
    checker=owned('c');(checker/oracle.diffuse).write_bytes(checker_dds())
    def positive(label,root,extra):
        frame=render(label,root,extra);m,pixels,width,height=frame;data=oracle.check(m['asset'],root)
        sm,ex,projection=samples(data,m['render']['camera'],width,height,m['asset']['surfaces'][0]['material'])
        scored=verify_checker(pixels,width,sm,ex,m['asset']['surfaces'][0]['material'])
        shared.save(work/(label+'-numeric.json'),{'camera':m['render']['camera'],'projection':projection,'checker':scored,
            'source_numeric':{k:data[k] for k in ('positions','positions_q','uvs','indices','normals','world','path')}})
        report[label]={'projection':{'projected_bounds':projection['projected_bounds'],'sample_count':projection['sample_count'],
                                    'degenerate':projection['degenerate']},
                       'checker':{'checked_samples':scored['checked_samples'],'colors':scored['colors']},
                       'evidence':label+'-numeric.json'}
        assert len(projection['degenerate'])==5
        return frame,sm,data
    baseline,base_samples,base_data=positive('c',checker,locks)
    assert baseline[0]['render']['camera']['target_locked'] and baseline[0]['render']['camera']['span_locked']
    close(baseline[0]['render']['camera']['view_clip_matrix'],camera['view_clip_matrix'])
    uvroot=owned('u');(uvroot/oracle.diffuse).write_bytes(checker_dds());meshpath=uvroot/oracle.mesh
    packed=bytearray(meshpath.read_bytes());section=next(s for s in source['mesh']['sections'] if s['name']=='uv1')
    for i,(u,v) in enumerate(source['uvs']):struct.pack_into('<2e',packed,section['start']+i*4,.5*u+.25,1.5*v+.125)
    meshpath.write_bytes(packed);uv,uv_samples,uv_data=positive('u',uvroot,locks)
    assert uv_data['positions']==base_data['positions'] and uv_data['indices']==base_data['indices'] and uv_data['world']==base_data['world']
    assert set(base_samples)==set(uv_samples)
    changed=sum(baseline[1][(y*w+x)*4:(y*w+x)*4+3]!=uv[1][(y*w+x)*4:(y*w+x)*4+3] for x,y in base_samples)
    assert changed>30;report['u']['changed_interior_pixels']=changed
    transformed=owned('t');(transformed/oracle.diffuse).write_bytes(checker_dds());nif=transformed/a.input
    packed=bytearray(nif.read_bytes());root_node=source['scene']['nodes'][source['path'][0]];at=root_node['raw13']['offset']
    angle=math.radians(13);span=camera['vertical_span']
    struct.pack_into('<13f',packed,at,span*.07,span*.03,-span*.04,math.cos(angle),-math.sin(angle),0,
                     math.sin(angle),math.cos(angle),0,0,0,1,.83)
    nif.write_bytes(packed);trs,_,trs_data=positive('t',transformed,locks)
    assert trs_data['world']!=base_data['world'] and trs_data['positions']==base_data['positions'] and trs_data['indices']==base_data['indices']
    assert report['t']['projection']['projected_bounds']!=report['c']['projection']['projected_bounds'] and trs[1]!=baseline[1]
    other,_,_=positive('v',checker,camera_arguments(camera,yaw=70,pitch=15))
    assert other[0]['render']['camera']['yaw_degrees']==70 and other[0]['render']['camera']['pitch_degrees']==15
    close(other[0]['render']['camera']['target'],camera['target'])
    assert other[0]['render']['camera']['vertical_span']==camera['vertical_span']
    assert other[0]['render']['camera']['view_clip_matrix']!=camera['view_clip_matrix'] and other[1]!=baseline[1]
    for index,path in enumerate((oracle.logical,oracle.mesh,oracle.diffuse)):
        root=owned('m'+str(index));(root/path).unlink();render('m'+str(index),root,error='missing_asset')
    call('mc',['render-geometry',*args(cdb_path=work/'absent.cdb'),'--out',work/'mc'],'missing_asset');assert not (work/'mc').exists()
    for label,selection in [('block',{'block':0}),('blockrange',{'block':source['scene']['header']['block_count']}),('slot',{'slot':4})]:
        call(label,['render-geometry',*args(**selection),'--out',work/label],'invalid_arguments');assert not (work/label).exists()
    binding=source['binding'];selected=source['selected'];node=source['scene']['nodes'][source['path'][0]]
    cases=[('shader',binding['shader_ref_offset'],'I',0,'unsupported_shader'),
           ('ref',binding['shader_ref_offset'],'I',source['scene']['header']['block_count'],'malformed_input'),
           ('noshader',binding['shader_ref_offset'],'I',0xffffffff,'missing_shader'),
           ('count',source['slot']['declaration']['offset'],'I',source['slot']['index_count']+3,'geometry_count_mismatch'),
           ('vertices',source['slot']['declaration']['offset']+4,'I',source['slot']['vertex_count']+1,'geometry_count_mismatch'),
           ('skin',binding['skin_ref_offset'],'I',0,'unsupported_skin'),
           ('alpha',binding['alpha_ref_offset'],'I',0,'unsupported_alpha'),
           ('controller',binding['geometry']['controller_offset'],'I',0,'unsupported_controller'),
           ('shadercontroller',binding['shader']['controller_offset'],'I',0,'unsupported_controller'),
           ('inline',selected['flags_raw']['offset'],'I',selected['flags']|0x200,'unsupported_inline_geometry'),
           ('hidden',selected['flags_raw']['offset'],'I',selected['flags']|1,'hidden_geometry'),
           ('negative',node['raw13']['offset']+48,'f',-1,'negative_determinant')]
    for i,(label,offset,fmt,value,error) in enumerate(cases):
        root=owned('b'+str(i));path=root/oracle.logical;payload=bytearray(path.read_bytes());struct.pack_into('<'+fmt,payload,offset,value);path.write_bytes(payload)
        render('b'+str(i),root,error=error)
    root=owned('path');p=root/oracle.logical;payload=bytearray(p.read_bytes());field=source['slot']['mesh_name']
    payload[field['offset']:field['offset']+3]=b'../';p.write_bytes(payload);render('path',root,error='unsafe_path')
    root=owned('index');p=root/oracle.mesh;payload=bytearray(p.read_bytes());struct.pack_into('<H',payload,8,len(source['positions']));p.write_bytes(payload)
    render('index',root,error='index_out_of_range')
    for label,edit,error in [('dx',lambda b:b[:128]+struct.pack('<I',71)+b[132:],'unsupported_format'),
                             ('dxshort',lambda b:b[:139],'malformed_input')]:
        root=owned(label);p=root/oracle.diffuse;p.write_bytes(edit(p.read_bytes()));render(label,root,error=error)
    for label,extra,error in [('flag',['--bogus','x'],'invalid_arguments'),('hardware',['--device','hardware'],'unsupported_feature')]:
        render(label,error=error,extra=extra)
    unsafe=['inspect-geometry',*args()];unsafe[unsafe.index('--input')+1]='../escape.nif';call('unsafe',unsafe,'unsafe_path')
    protected=owned('p')
    for label,out in [('old',work/'o'),('root',protected),('inside',protected/'new'),('ancestor',work),
                      ('input',protected/oracle.logical),('cdbparent',cdb.parent),('cdbinside',cdb.parent/('sp-'+uuid.uuid4().hex[:12]))]:
        was=out.exists();render(label,protected,error='output_exists' if label=='old' else 'unsafe_path',destination=out)
        assert out.exists()==was
    moved=work/'原生-é';moved.mkdir();exe=moved/'bgs-scene.exe';shutil.copyfile(runner.exe,exe)
    clean={k:v for k,v in runner.env.items() if k.upper() not in ('PYTHONPATH','PYTHONHOME','VIRTUAL_ENV','CONDA_PREFIX')}
    clean['PATH']=str(Path(os.environ['SystemRoot'])/'System32')
    relocation=render('z',exe=exe,env=clean);oracle.check(relocation[0]['asset'],fixture,original=True)
    assert relocation[0]['native_process']['image']==str(exe) and list(moved.iterdir())==[exe]
    assert relocation[1]==raw and shared.digest(exe)==shared.digest(runner.exe)
    records=runner.records;assert len(records)==41 and sum(r['exit_code']==0 for r in records)==8
    assert len(checkpoints)==82 and all(row['equal'] for row in checkpoints)
    assert all(r['lifecycle_identity_complete'] and r['job_active_process_zero_observed'] and r['final_accounting']['active_processes']==0 for r in records)
    report.update(calls={'total':len(records),'positive':8,'negative':33},source_hashes_unchanged=True,
                  oracle_sources=oracle.helper_sources,relocation={'exe_only':True,'system32_only_path':clean['PATH']})
    return report


def main():
    p=argparse.ArgumentParser()
    for flag in ('exe','fixture','cdb','oracle-root','mesh-reader','material-oracle','work-root'):p.add_argument('--'+flag,type=Path,required=True)
    p.add_argument('--input',required=True);p.add_argument('--geometry-block',type=int,required=True);p.add_argument('--mesh-slot',type=int,default=0)
    a=p.parse_args()
    if os.name!='nt':raise RuntimeError('Windows required before filesystem side effects')
    a.fixture=a.fixture.resolve(strict=True);a.cdb=a.cdb.resolve(strict=True);a.work_root=a.work_root.resolve(strict=True)
    assert a.work_root.is_dir() and a.work_root!=Path(a.work_root.anchor)
    assert not (a.work_root.is_relative_to(a.fixture) or a.fixture.is_relative_to(a.work_root) or
                a.work_root.is_relative_to(a.cdb.parent) or a.cdb.parent.is_relative_to(a.work_root))
    a.input=logical(a.input);work=a.work_root/('s-'+uuid.uuid4().hex[:16]);preflight=output_preflight(work)
    work.mkdir();roots={work.anchor,Path(os.environ['SystemRoot']).anchor}
    entries=lambda:{r:sorted(p.name for p in Path(r).iterdir()) for r in roots};before=entries()
    shared.save(work/'root-before.json',before);shared.save(work/'output-path-preflight.json',preflight)
    result={'ok':False,'work':str(work)}
    try:
        runner=shared.Runner(work,a.exe.resolve(strict=True));result['checks']=acceptance(runner,a);result['ok']=True
    except Exception as error:result.update(error=str(error),traceback=traceback.format_exc())
    finally:
        after=entries();shared.save(work/'root-after.json',after);result['drive_roots_unchanged']=before==after
        if before!=after:result['ok']=False
        shared.save(work/'verification.json',result);print(json.dumps(result,ensure_ascii=False))
    return 0 if result['ok'] else 1


if __name__=='__main__':raise SystemExit(main())
